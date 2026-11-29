// Free Movement - Fase 3: teste de REDE com o ProtocolGame e o Game reais.
//
// Pacotes 0xEA são injetados em ProtocolGame::parsePacket (o mesmo ponto onde o Connection entrega
// o pacote já descriptografado) e os bytes 0x4E de saída são lidos do buffer de saída do protocolo,
// antes de qualquer criptografia. O Dispatcher roda de verdade em outra thread (como no servidor);
// o teste sincroniza com ele por uma tarefa-sentinela, então nunca há duas threads mexendo no jogo.
// Ver tools/run_engine_tests.sh (compila/linka como o servidor, menos otserv.cpp).
// Executar a partir de projeto-otserver/server.

#include "otpch.h"

#include "item.h"
#include "player.h"

#include "actions.h"
#include "chat.h"
#include "configmanager.h"
#include "creatureevent.h"
#include "events.h"
#include "globalevent.h"
#include "movement.h"
#include "spells.h"
#include "talkaction.h"
#include "weapons.h"
#include "databasetasks.h"
#include "game.h"
#include "monsters.h"
#include "physicssystem.h"
#include "outputmessage.h"
#include "protocolgame.h"
#include "freemovenet.h"
#include "rsa.h"
#include "scheduler.h"
#include "tasks.h"
#include "tile.h"
#include "vocation.h"

#include <cstdio>
#include <future>
#include <vector>

DatabaseTasks g_databaseTasks;
Dispatcher g_dispatcher;
Scheduler g_scheduler;
Game g_game;
ConfigManager g_config;
Monsters g_monsters;
Vocations g_vocations;
RSA g_RSA;
std::mutex g_loaderLock;
std::condition_variable g_loaderSignal;
std::unique_lock<std::mutex> g_loaderUniqueLock(g_loaderLock);

extern Actions* g_actions;
extern CreatureEvents* g_creatureEvents;
extern Chat* g_chat;
extern Events* g_events;
extern GlobalEvents* g_globalEvents;
extern Spells* g_spells;
extern TalkActions* g_talkActions;
extern MoveEvents* g_moveEvents;
extern Weapons* g_weapons;

using namespace Physics;

static int fails = 0, total = 0;
#define CHECK(c) do { ++total; if (!(c)) { ++fails; std::printf("  FALHOU %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

// Acesso de teste (declarado friend em ProtocolGame e Player).
struct FreeMoveTestAccess {
	static ProtocolGame_ptr attach(Player* p)
	{
		auto proto = std::make_shared<ProtocolGame>(nullptr);
		proto->player = p;
		proto->acceptPackets = true;
		p->client = proto;
		return proto;
	}
	static void detach(Player* p) { p->client.reset(); }
	static void releaseProtocol(const ProtocolGame_ptr& proto) { proto->release(); }
	static void feed(const ProtocolGame_ptr& proto, const std::vector<uint8_t>& bytes)
	{
		NetworkMessage msg;
		for (uint8_t b : bytes) {
			msg.addByte(b);
		}
		msg.setBufferPosition(0);
		proto->parsePacket(msg);
	}
	// Tudo que o servidor escreveu para este cliente desde a última chamada.
	static std::vector<uint8_t> take(const ProtocolGame_ptr& proto)
	{
		std::vector<uint8_t> out;
		OutputMessage_ptr& buf = proto->getCurrentBuffer();
		if (buf) {
			out.assign(buf->getBuffer() + NetworkMessage::INITIAL_BUFFER_POSITION,
			           buf->getBuffer() + NetworkMessage::INITIAL_BUFFER_POSITION + buf->getLength());
			buf.reset();
		}
		return out;
	}
};

static void dispatcherSync() // espera o Dispatcher esvaziar tudo que foi enfileirado até aqui
{
	std::promise<void> done;
	g_dispatcher.addTask(createTask([&done]() { done.set_value(); }));
	done.get_future().wait();
}

static std::vector<uint8_t> helloPkt(uint8_t version)
{
	std::vector<uint8_t> v;
	struct W { std::vector<uint8_t>& v; void u8(uint8_t x) { v.push_back(x); } void u16(uint16_t x) { v.push_back(x & 0xFF); v.push_back(x >> 8); }
	           void u32(uint32_t) {} void i16(int16_t) {} } w{v};
	FreeMoveProto::writeHello(w, version);
	return v;
}

static std::vector<uint8_t> inputPkt(uint8_t seq, int dx, int dy)
{
	std::vector<uint8_t> v;
	struct W { std::vector<uint8_t>& v; void u8(uint8_t x) { v.push_back(x); } void u16(uint16_t) {} void u32(uint32_t) {} void i16(int16_t) {} } w{v};
	FreeMoveProto::Input in;
	in.seq = seq; in.dirX = static_cast<int8_t>(dx); in.dirY = static_cast<int8_t>(dy);
	FreeMoveProto::writeInput(w, in);
	return v;
}

// Decodifica uma sequência de mensagens 0x4E (CONFIG/STATE) de um buffer de saída.
struct Decoded {
	std::vector<FreeMoveProto::Config> configs;
	std::vector<FreeMoveProto::State> states;
	std::vector<uint8_t> otherOpcodes; // 0xB5 (cancel walk) etc.
	bool malformed = false;
};
static Decoded decode(const std::vector<uint8_t>& bytes)
{
	Decoded d;
	NetworkMessage msg;
	for (uint8_t b : bytes) msg.addByte(b);
	msg.setBufferPosition(0);
	FreeMoveReader r{msg};
	size_t consumed = 0;
	while (consumed < bytes.size()) {
		const uint8_t op = msg.getByte();
		if (op == FreeMoveProto::SERVER_OPCODE) {
			const uint8_t sub = msg.getByte();
			if (sub == FreeMoveProto::S_CONFIG) {
				FreeMoveProto::Config c;
				if (!FreeMoveProto::readConfig(r, c)) { d.malformed = true; break; }
				d.configs.push_back(c);
				consumed += 2 + 6;
			} else if (sub == FreeMoveProto::S_STATE) {
				FreeMoveProto::State s;
				if (!FreeMoveProto::readState(r, s)) { d.malformed = true; break; }
				d.states.push_back(s);
				consumed += 2 + 17;
			} else { d.malformed = true; break; }
		} else {
			d.otherOpcodes.push_back(op);
			consumed = bytes.size(); // opcodes legados não são decodificados aqui
		}
	}
	return d;
}

static Player* newPlayer(const char* name, const Position& pos)
{
	Player* p = new Player(nullptr);
	p->setName(name);
	p->setVocation(1);
	p->setGroup(g_game.groups.getGroup(1)); // queryAdd consulta group->access ao entrar em tile ocupado
	if (!g_game.internalPlaceCreature(p, pos, false, true)) {
		std::printf("  ERRO: internalPlaceCreature falhou para %s\n", name);
		std::exit(2);
	}
	g_game.addPlayer(p); // Game::getPlayerByID só enxerga jogadores registrados (o login real faz isto)
	return p;
}

static int64_t fakeNow = 1000000;
static void tickFor(int ms)
{
	for (int t = 0; t < ms; t += 50) {
		fakeNow += 50;
		g_physics.tick();
	}
}

int main()
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	if (!g_config.load()) { std::printf("ERRO: config.lua\n"); return 2; }
	if (!g_game.groups.load()) { std::printf("ERRO: groups\n"); return 2; }
	if (!g_vocations.loadFromXml()) { std::printf("ERRO: vocations\n"); return 2; }
	if (!Item::items.loadFromOtb("data/items/items.otb")) { std::printf("ERRO: items.otb\n"); return 2; }
	if (!Item::items.loadFromXml()) { std::printf("ERRO: items.xml\n"); return 2; }
	g_actions = new Actions(); g_creatureEvents = new CreatureEvents(); g_chat = new Chat();
	g_events = new Events(); g_globalEvents = new GlobalEvents(); g_spells = new Spells();
	g_talkActions = new TalkActions(); g_moveEvents = new MoveEvents(); g_weapons = new Weapons();

	uint16_t groundId = 0;
	for (uint16_t id = 100; id < 3000 && !groundId; ++id) {
		const ItemType& it = Item::items.getItemType(id);
		if (it.id && it.isGroundTile() && !it.blockSolid && it.speed == 150) groundId = id;
	}
	if (!groundId) { std::printf("ERRO: chão não encontrado\n"); return 2; }
	const int Z = 7;
	for (int x = 80; x <= 200; ++x) {
		for (int y = 80; y <= 130; ++y) {
			Tile* tile = new StaticTile(x, y, Z);
			g_game.map.setTile(x, y, Z, tile);
			tile->internalAddThing(Item::CreateItem(groundId));
		}
	}

	g_game.setGameState(GAME_STATE_NORMAL);
	g_dispatcher.start();
	g_physics.setClock([]() { return fakeNow; }); // o sink padrão (rede) NÃO é substituído: é o que se testa

	Player* a = newPlayer("A", Position(100, 100, Z));
	Player* b = newPlayer("B-sem-hello", Position(100, 101, Z));
	Player* c = newPlayer("C-com-hello", Position(100, 102, Z));
	Player* far = newPlayer("Longe", Position(190, 100, Z)); // fora da área visível
	auto pa = FreeMoveTestAccess::attach(a);
	auto pb = FreeMoveTestAccess::attach(b);
	auto pc = FreeMoveTestAccess::attach(c);
	auto pf = FreeMoveTestAccess::attach(far);
	const auto drain = [&]() { FreeMoveTestAccess::take(pa); FreeMoveTestAccess::take(pb); FreeMoveTestAccess::take(pc); FreeMoveTestAccess::take(pf); };

	// -------------------------------------------------------------- 1) recurso DESLIGADO
	std::printf("== 1) freeMovement=false: HELLO e INPUT são ignorados (nem enfileira) ==\n");
	CHECK(!g_config.getBoolean(ConfigManager::FREE_MOVEMENT));
	FreeMoveTestAccess::feed(pa, helloPkt(FreeMoveProto::CONTRACT_VERSION));
	dispatcherSync();
	CHECK(FreeMoveTestAccess::take(pa).empty());
	CHECK(!a->supportsFreeMove());
	FreeMoveTestAccess::feed(pa, inputPkt(1, 1, 0));
	dispatcherSync();
	CHECK(g_physics.size() == 0);

	g_config.setBoolean(ConfigManager::FREE_MOVEMENT, true);

	// -------------------------------------------------------------- 2) INPUT antes do HELLO
	std::printf("== 2) INPUT sem HELLO é ignorado ==\n");
	FreeMoveTestAccess::feed(pa, inputPkt(1, 1, 0));
	dispatcherSync();
	CHECK(g_physics.size() == 0);
	CHECK(FreeMoveTestAccess::take(pa).empty());

	// -------------------------------------------------------------- 3) HELLO com versão errada
	std::printf("== 3) HELLO de versão incompatível: recebe CONFIG, mas não entra no modo físico ==\n");
	FreeMoveTestAccess::feed(pb, helloPkt(FreeMoveProto::CONTRACT_VERSION + 1));
	dispatcherSync();
	{
		const Decoded d = decode(FreeMoveTestAccess::take(pb));
		CHECK(!d.malformed && d.configs.size() == 1);
		CHECK(!b->supportsFreeMove());
	}
	FreeMoveTestAccess::feed(pb, inputPkt(1, 1, 0));
	dispatcherSync();
	CHECK(g_physics.size() == 0);

	// -------------------------------------------------------------- 4) HELLO válido
	std::printf("== 4) HELLO válido: CONFIG exato (8 bytes) e supportsFreeMove ==\n");
	FreeMoveTestAccess::feed(pa, helloPkt(FreeMoveProto::CONTRACT_VERSION));
	dispatcherSync();
	{
		const std::vector<uint8_t> raw = FreeMoveTestAccess::take(pa);
		CHECK(raw.size() == 8);
		const Decoded d = decode(raw);
		CHECK(!d.malformed && d.configs.size() == 1);
		if (!d.configs.empty()) {
			CHECK(d.configs[0].version == FreeMoveProto::CONTRACT_VERSION);
			CHECK(d.configs[0].unitsPerTile == UNITS_PER_TILE);
			CHECK(d.configs[0].halfExtentUnits == PhysicsBody::DEFAULT_HALF_EXTENT);
		}
		CHECK(a->supportsFreeMove());
	}
	FreeMoveTestAccess::feed(pc, helloPkt(FreeMoveProto::CONTRACT_VERSION));
	FreeMoveTestAccess::feed(pf, helloPkt(FreeMoveProto::CONTRACT_VERSION));
	dispatcherSync();
	drain();

	// -------------------------------------------------------------- 5) INPUT -> movimento -> STATE
	std::printf("== 5) INPUT válido move o jogador e os STATEs chegam a quem vê (e só a quem vê) ==\n");
	FreeMoveTestAccess::feed(pa, inputPkt(42, 1, 0));
	dispatcherSync();
	CHECK(g_physics.size() == 1);
	for (int t = 0; t < 600; t += 50) {
		fakeNow += 50;
		if (t % 250 == 0) { FreeMoveTestAccess::feed(pa, inputPkt(42, 1, 0)); dispatcherSync(); }
		g_physics.tick();
	}
	const Decoded da = decode(FreeMoveTestAccess::take(pa));
	const Decoded dc = decode(FreeMoveTestAccess::take(pc));
	const Decoded db = decode(FreeMoveTestAccess::take(pb));
	const Decoded df = decode(FreeMoveTestAccess::take(pf));
	CHECK(!da.malformed && !da.states.empty());
	CHECK(!dc.malformed && dc.states.size() == da.states.size()); // quem vê e fez HELLO recebe o mesmo
	CHECK(db.states.empty() && db.configs.empty());               // sem HELLO: nada
	CHECK(df.states.empty());                                     // fora da visão: nada
	if (!da.states.empty()) {
		const FreeMoveProto::State& last = da.states.back();
		CHECK(last.creatureId == a->getID());
		CHECK(last.ackSeq == 42);
		CHECK(last.velX > 0 && last.velY == 0);
		CHECK(last.tileX >= 100 && last.z == Z);
		CHECK(a->getPosition().x >= 100);
	}

	// -------------------------------------------------------------- 6) walk legado com modo físico ativo
	std::printf("== 6) com HELLO válido o walking legado é recusado (0xB5) e não move ==\n");
	drain();
	const Position before = a->getPosition();
	const auto countCancels = [](const std::vector<uint8_t>& raw) { int n = 0; for (uint8_t v : raw) { if (v == 0xB5) ++n; } return n; };
	// (a) um passo legado (0x68 = oeste) tem que ser recusado sozinho
	FreeMoveTestAccess::feed(pa, {0x68});
	dispatcherSync();
	CHECK(countCancels(FreeMoveTestAccess::take(pa)) == 1);
	CHECK(a->getPosition() == before);
	// (b) um autowalk legado (0x64, 1 passo, direção 1 = leste) tem que ser recusado sozinho
	FreeMoveTestAccess::feed(pa, {0x64, 0x01, 0x01});
	dispatcherSync();
	CHECK(countCancels(FreeMoveTestAccess::take(pa)) == 1);
	CHECK(a->getPosition() == before);
	tickFor(100);
	drain();

	// Controle: SEM HELLO válido o caminho legado continua aceitando o passo (não manda 0xB5).
	FreeMoveTestAccess::feed(pb, {0x68});
	dispatcherSync();
	{
		const std::vector<uint8_t> raw = FreeMoveTestAccess::take(pb);
		int cancels = 0;
		for (uint8_t v : raw) { if (v == 0xB5) ++cancels; }
		CHECK(cancels == 0);
	}
	CHECK(b->getPosition() != Position(100, 101, Z)); // e o legado de fato andou (sem HELLO)
	drain();

	// -------------------------------------------------------------- 7) pacotes malformados
	std::printf("== 7) pacotes truncados/ inválidos/ desconhecidos não afetam o servidor ==\n");
	g_physics.disable(a->getID()); // volta ao estado limpo
	CHECK(g_physics.size() == 0);
	const size_t sizeBefore = g_physics.size();
	FreeMoveTestAccess::feed(pa, {0xEA});                   // só o opcode
	FreeMoveTestAccess::feed(pa, {0xEA, 0x00});             // HELLO sem versão
	FreeMoveTestAccess::feed(pa, {0xEA, 0x01});             // INPUT sem seq
	FreeMoveTestAccess::feed(pa, {0xEA, 0x01, 0x05});       // INPUT sem dir
	FreeMoveTestAccess::feed(pa, {0xEA, 0x01, 0x05, 0xFF}); // bits de direção sobrando
	FreeMoveTestAccess::feed(pa, {0xEA, 0x01, 0x05, 0x03}); // valor 3 no eixo X
	FreeMoveTestAccess::feed(pa, {0xEA, 0x7F, 0x01, 0x02}); // subtipo desconhecido
	dispatcherSync();
	CHECK(g_physics.size() == sizeBefore);
	CHECK(FreeMoveTestAccess::take(pa).empty());
	CHECK(a->supportsFreeMove()); // o HELLO anterior continua valendo

	// -------------------------------------------------------------- 8) flood
	std::printf("== 8) flood de INPUT: limitado pelo balde e sem travar ==\n");
	drain();
	for (int i = 0; i < 500; ++i) {
		FreeMoveTestAccess::feed(pa, inputPkt(static_cast<uint8_t>(i), (i % 3) - 1, ((i / 3) % 3) - 1));
	}
	dispatcherSync();
	CHECK(g_physics.size() == 1);
	tickFor(1500);
	{
		const Decoded d = decode(FreeMoveTestAccess::take(pa));
		CHECK(!d.malformed);
		// 500 INPUTs no mesmo instante: o balde (20) aceita só uma parte; o servidor responde com a
		// cadência normal de STATE (200 ms em movimento), nunca um STATE por pacote recebido.
		CHECK(d.states.size() < 60);
		std::printf("   STATEs recebidos após flood: %zu\n", d.states.size());
	}

	// -------------------------------------------------------------- 9) desconexão
	std::printf("== 9) cliente desconectado (client==null): a física segue sem crash ==\n");
	FreeMoveTestAccess::feed(pa, inputPkt(1, 1, 0));
	dispatcherSync();
	FreeMoveTestAccess::detach(a);
	tickFor(300);
	CHECK(g_physics.isEnabled(a->getID())); // a física não depende do cliente estar conectado
	FreeMoveTestAccess::attach(a);

	// -------------------------------------------------------------- 9b) o HELLO vale só por conexão
	std::printf("== 9b) HELLO não é herdado: release() e connect() zeram o modo ==\n");
	{
		Player* r = newPlayer("Reconecta", Position(110, 110, Z));
		auto pr = FreeMoveTestAccess::attach(r);
		FreeMoveTestAccess::feed(pr, helloPkt(FreeMoveProto::CONTRACT_VERSION));
		dispatcherSync();
		FreeMoveTestAccess::feed(pr, inputPkt(1, 1, 0));
		dispatcherSync();
		CHECK(r->supportsFreeMove());
		CHECK(g_physics.isEnabled(r->getID()));
		r->incrementReferenceCounter(); // release() faz decrementReferenceCounter(): o par que connect() faz no servidor real
		FreeMoveTestAccess::releaseProtocol(pr); // conexão caiu; o Player fica no mundo
		CHECK(!r->supportsFreeMove());
		CHECK(!g_physics.isEnabled(r->getID())); // e a física do cliente que caiu foi solta
		// connect() não é executável aqui (exige uma Connection real: isConnectionExpired()); ele chama
		// a mesma resetFreeMoveSession(), que é exercitada diretamente com um estado "herdado" artificial.
		r->setFreeMoveHello(true);
		g_physics.enable(r);
		r->resetFreeMoveSession();
		CHECK(!r->supportsFreeMove());
		CHECK(!g_physics.isEnabled(r->getID()));
		auto pr2 = FreeMoveTestAccess::attach(r);
		FreeMoveTestAccess::feed(pr2, inputPkt(1, 1, 0)); // INPUT sem HELLO novo: ignorado
		dispatcherSync();
		CHECK(!g_physics.isEnabled(r->getID()));
	}

	// -------------------------------------------------------------- 10) desligar em runtime
	std::printf("== 10) desligar freeMovement em runtime volta ao legado ==\n");
	g_config.setBoolean(ConfigManager::FREE_MOVEMENT, false);
	CHECK(!a->supportsFreeMove());
	tickFor(100);
	CHECK(g_physics.size() == 0);
	g_config.setBoolean(ConfigManager::FREE_MOVEMENT, true);

	g_dispatcher.shutdown();
	g_dispatcher.join();
	std::printf("\n%d verificacoes, %d falhas\n", total, fails);
	return fails == 0 ? 0 : 1;
}

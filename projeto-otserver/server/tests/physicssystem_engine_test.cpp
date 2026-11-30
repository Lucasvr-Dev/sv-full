// Free Movement - Fase 2: teste de INTEGRAÇÃO do PhysicsSystem com o engine real do TFS
// (Game, Map, Tile, Player, itens carregados de data/items/items.otb).
//
// Não é um teste unitário: precisa linkar todos os objetos do servidor, menos otserv.cpp
// (as globais que o otserv.cpp define estão repetidas aqui). Ver tools/run_engine_tests.sh.
// O relógio é falso e os ticks são manuais: o resultado é determinístico, sem threads.
// Executar a partir de projeto-otserver/server (usa config.lua e data/).

#include "otpch.h"

// player.h/item.h primeiro: movement.h usa tipos (slots_t) declarados por eles.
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
#include "item.h"
#include "monster.h"
#include "monsters.h"
#include "player.h"
#include "physicssystem.h"
#include "rsa.h"
#include "scheduler.h"
#include "tasks.h"
#include "tile.h"
#include "vocation.h"

#include <cmath>
#include <cstdio>
#include <vector>

// Globais que o otserv.cpp define (não linkamos o otserv.cpp porque ele tem o main()).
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

// Subsistemas que o servidor real cria em ScriptingManager::loadScriptSystems (scriptmanager.cpp:51-104).
// O caminho de movimento consulta g_moveEvents (onStepIn/onStepOut) e outros; aqui entram vazios, sem
// carregar nenhum script Lua. Definidos em scriptmanager.cpp, que o link já inclui.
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
#define CHECK_NEAR(a, b, tol) do { ++total; const long long _a = (a), _b = (b); if (std::llabs(_a - _b) > (tol)) { ++fails; \
	std::printf("  FALHOU %s:%d  %s ~= %s (%lld vs %lld, tol %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b, (long long)(tol)); } } while (0)

static int64_t fakeNow = 1000000;
static std::vector<FreeMoveProto::State> captured;
static const int FLOOR_Z = 7;
static const int MIN_C = 80, MAX_C = 130;

static void tickFor(int ms)
{
	for (int t = 0; t < ms; t += 50) {
		fakeNow += 50;
		g_physics.tick();
	}
}

static bool boxOverlapsTile(const PhysicsBody& b, int tx, int ty)
{
	const PhysicalPosition& p = b.getPosition();
	const int64_t x0 = p.x - b.getHalfExtentX(), x1 = p.x + b.getHalfExtentX();
	const int64_t y0 = p.y - b.getHalfExtentY(), y1 = p.y + b.getHalfExtentY();
	const int64_t tx0 = static_cast<int64_t>(tx) * UNITS_PER_TILE, tx1 = tx0 + UNITS_PER_TILE;
	const int64_t ty0 = static_cast<int64_t>(ty) * UNITS_PER_TILE, ty1 = ty0 + UNITS_PER_TILE;
	return x0 < tx1 && x1 > tx0 && y0 < ty1 && y1 > ty0;
}

static Player* newPlayer(const char* name, const Position& pos)
{
	Player* p = new Player(nullptr);
	p->setName(name);
	p->setVocation(1);
	p->setGroup(g_game.groups.getGroup(1)); // collectObstacles/queryAdd consultam group->access
	// internalPlaceCreature: coloca no mapa e registra o ID, sem o login de Game::placeCreature
	// (Player::onCreatureAppear(isLogin) consulta o banco de dados, que não existe aqui).
	const bool placed = g_game.internalPlaceCreature(p, pos, false, true);
	if (!placed) {
		std::printf("  ERRO: internalPlaceCreature falhou para %s\n", name);
		std::exit(2);
	}
	return p;
}

static bool anyFlag(uint8_t flag)
{
	for (const auto& s : captured) {
		if (s.flags & flag) {
			return true;
		}
	}
	return false;
}

int main()
{
	std::setvbuf(stdout, nullptr, _IONBF, 0); // se travar, a saída até ali não se perde
	std::printf("== inicialização do engine ==\n");
	if (!g_config.load()) { std::printf("ERRO: config.lua\n"); return 2; }
	if (!g_game.groups.load()) { std::printf("ERRO: groups\n"); return 2; }
	if (!g_vocations.loadFromXml()) { std::printf("ERRO: vocations\n"); return 2; }
	if (!Item::items.loadFromOtb("data/items/items.otb")) { std::printf("ERRO: items.otb\n"); return 2; }
	if (!Item::items.loadFromXml()) { std::printf("ERRO: items.xml\n"); return 2; }
	g_actions = new Actions(); g_creatureEvents = new CreatureEvents(); g_chat = new Chat();
	g_events = new Events(); g_globalEvents = new GlobalEvents(); g_spells = new Spells();
	g_talkActions = new TalkActions(); g_moveEvents = new MoveEvents(); g_weapons = new Weapons();

	// Escolhe um chão (velocidade 150) e uma parede sólida reais do items.otb.
	uint16_t groundId = 0, wallId = 0;
	for (uint16_t id = 100; id < 3000 && (!groundId || !wallId); ++id) {
		const ItemType& it = Item::items.getItemType(id);
		if (it.id == 0) continue;
		if (!groundId && it.isGroundTile() && !it.blockSolid && it.speed == 150) groundId = id;
		if (!wallId && it.blockSolid && !it.isGroundTile() && !it.moveable && !it.pickupable && !it.isDoor() && !it.isTeleport()) wallId = id;
	}
	std::printf("chão id=%u, parede id=%u\n", groundId, wallId);
	if (!groundId || !wallId) { std::printf("ERRO: não achei chão/parede\n"); return 2; }

	// Mapa em memória: piso de MIN_C..MAX_C, com UMA parede em (105,100).
	for (int x = MIN_C; x <= MAX_C; ++x) {
		for (int y = MIN_C; y <= MAX_C; ++y) {
			Tile* tile = new StaticTile(x, y, FLOOR_Z);
			g_game.map.setTile(x, y, FLOOR_Z, tile);
			tile->internalAddThing(Item::CreateItem(groundId));
			if (x == 105 && y == 100) {
				tile->internalAddThing(Item::CreateItem(wallId));
			}
		}
	}
	CHECK(g_game.map.getTile(105, 100, FLOOR_Z)->hasFlag(TILESTATE_BLOCKSOLID));
	CHECK(!g_game.map.getTile(104, 100, FLOOR_Z)->hasFlag(TILESTATE_BLOCKSOLID));

	g_physics.setClock([]() { return fakeNow; });
	g_physics.setStateSink([](Creature* c, const FreeMoveProto::State& s) {
		(void)c;
		captured.push_back(s);
	});

	// ---------------------------------------------------------------- 1) recurso DESLIGADO
	std::printf("== 1) freeMovement=false (padrão): nada muda no legado ==\n");
	CHECK(!g_config.getBoolean(ConfigManager::FREE_MOVEMENT)); // padrão vindo do config.lua do repositório
	Player* p1 = newPlayer("Off", Position(100, 90, FLOOR_Z));
	CHECK(!g_physics.enable(p1));
	CHECK(!g_physics.handleInput(p1, 1, 1, 0));
	CHECK(g_physics.size() == 0);
	tickFor(500);
	CHECK(p1->getPosition() == Position(100, 90, FLOOR_Z));
	CHECK(captured.empty());
	// O walking legado continua andando exatamente um tile por passo.
	CHECK(g_game.internalMoveCreature(p1, DIRECTION_EAST) == RETURNVALUE_NOERROR);
	CHECK(p1->getPosition() == Position(101, 90, FLOOR_Z));
	CHECK(p1->getDirection() == DIRECTION_EAST);
	CHECK(g_physics.size() == 0);

	g_config.setBoolean(ConfigManager::FREE_MOVEMENT, true);

	// ---------------------------------------------------------------- 2) movimento horizontal
	std::printf("== 2) horizontal: velocidade = a do walking legado ==\n");
	Player* p2 = newPlayer("Walker", Position(90, 110, FLOOR_Z));
	CHECK(g_physics.handleInput(p2, 7, 1, 0)); // ativa a física do jogador
	CHECK(g_physics.size() == 1);
	PhysicsBody* b2 = g_physics.getBody(p2->getID());
	CHECK(b2 != nullptr);
	CHECK(b2->getPosition().isCenteredInTile());
	const int64_t stepMs = p2->getStepDuration();
	std::printf("getStepDuration=%lld ms  (legado: 1 tile a cada %lld ms)\n", (long long)stepMs, (long long)stepMs);
	const int32_t startX = b2->getPosition().x;
	bool sawSubTile = false;
	int ticks = 0;
	// 10 tiles de tempo do legado => 10 tiles percorridos pela física (+- 2 unidades por arredondamento).
	for (int64_t t = 0; t < stepMs * 10; t += 50, ++ticks) {
		if (ticks % 5 == 0) g_physics.handleInput(p2, 7, 1, 0); // keepalive a cada 250 ms, como o cliente
		fakeNow += 50;
		g_physics.tick();
		if (!b2->getPosition().isCenteredInTile()) sawSubTile = true;
		CHECK(b2->getPosition().toTile<Position>() == p2->getPosition()); // posição lógica = tile do centro
	}
	const int64_t elapsed = static_cast<int64_t>(ticks) * 50;
	const int64_t expected = elapsed * UNITS_PER_TILE / stepMs; // unidades esperadas no tempo decorrido
	CHECK_NEAR(b2->getPosition().x - startX, expected, 8);
	CHECK(sawSubTile); // passou por posições fora do centro do tile
	CHECK(p2->getDirection() == DIRECTION_EAST);
	CHECK(p2->getPosition().y == 110);
	std::printf("deslocamento=%d unidades (esperado ~%lld), tile=%d\n", b2->getPosition().x - startX, (long long)expected, p2->getPosition().x);

	// ---------------------------------------------------------------- 3) parar em posição intermediária
	std::printf("== 3) parar no meio do tile (sem snapping) ==\n");
	captured.clear();
	fakeNow += 7; // desalinha de propósito
	CHECK(g_physics.handleInput(p2, 8, 0, 0));
	tickFor(500);
	const PhysicalPosition stopped = b2->getPosition();
	tickFor(500);
	CHECK(b2->getPosition() == stopped);        // ficou parado
	CHECK(!stopped.isCenteredInTile());         // e NÃO foi puxado para o centro do SQM
	CHECK(stopped.toTile<Position>() == p2->getPosition());
	CHECK(b2->getVelocityX() == 0 && b2->getVelocityY() == 0);

	// ---------------------------------------------------------------- 4) diagonal normalizada
	std::printf("== 4) diagonal: mesma velocidade total ==\n");
	Player* p4 = newPlayer("Diag", Position(85, 120, FLOOR_Z));
	Player* p4s = newPlayer("Straight", Position(85, 124, FLOOR_Z));
	CHECK(g_physics.handleInput(p4, 1, 1, 1));
	CHECK(g_physics.handleInput(p4s, 1, 1, 0));
	PhysicsBody* b4 = g_physics.getBody(p4->getID());
	PhysicsBody* b4s = g_physics.getBody(p4s->getID());
	const PhysicalPosition d0 = b4->getPosition(), s0 = b4s->getPosition();
	tickFor(1000);
	const double dd = std::hypot(double(b4->getPosition().x - d0.x), double(b4->getPosition().y - d0.y));
	const double ds = double(b4s->getPosition().x - s0.x);
	std::printf("diagonal=%.1f  reta=%.1f  razão=%.4f\n", dd, ds, dd / ds);
	CHECK(dd / ds > 0.99 && dd / ds < 1.01); // sem o "bônus" de 1.41x da diagonal ingênua
	CHECK(std::llabs((long long)(b4->getPosition().x - d0.x) - (long long)(b4->getPosition().y - d0.y)) <= 2);

	// ---------------------------------------------------------------- 5) parede e deslize
	std::printf("== 5) colisão com parede real e deslize ==\n");
	captured.clear();
	Player* p5 = newPlayer("Wall", Position(100, 100, FLOOR_Z));
	CHECK(g_physics.handleInput(p5, 1, 1, 0));
	PhysicsBody* b5 = g_physics.getBody(p5->getID());
	for (int i = 0; i < 80; ++i) {
		if (i % 5 == 0) g_physics.handleInput(p5, 1, 1, 0); // keepalive
		tickFor(50);
		CHECK(!boxOverlapsTile(*b5, 105, 100)); // invariante: a caixa nunca entra na parede
	}
	CHECK(b5->getPosition().x == tileToUnits(105) - b5->getHalfExtentX()); // encostou exatamente na borda
	CHECK(p5->getPosition() == Position(104, 100, FLOOR_Z));              // tile lógico coerente com o engine
	CHECK(anyFlag(FreeMoveProto::FLAG_BLOCKED));
	// Diagonal contra a parede: desliza para baixo e passa por baixo dela.
	const int32_t y0 = b5->getPosition().y;
	CHECK(g_physics.handleInput(p5, 2, 1, 1));
	for (int i = 0; i < 80; ++i) {
		if (i % 5 == 0) g_physics.handleInput(p5, 2, 1, 1); // keepalive
		tickFor(50);
		CHECK(!boxOverlapsTile(*b5, 105, 100));
	}
	CHECK(b5->getPosition().y > y0);                       // deslizou no eixo livre
	CHECK(b5->getPosition().x > tileToUnits(105));         // e passou pela parede quando saiu da linha dela
	CHECK(b5->getPosition().toTile<Position>() == p5->getPosition());
	CHECK(g_game.map.getTile(p5->getPosition())->getTopCreature() == p5);

	// ---------------------------------------------------------------- 6) movimento externo => ressincroniza
	std::printf("== 6) teleporte externo ressincroniza ==\n");
	captured.clear();
	CHECK(g_game.internalTeleport(p2, Position(110, 85, FLOOR_Z)) == RETURNVALUE_NOERROR);
	tickFor(50);
	CHECK(b2->getPosition() == PhysicalPosition::fromTile(Position(110, 85, FLOOR_Z)));
	CHECK(anyFlag(FreeMoveProto::FLAG_TELEPORT));

	// ---------------------------------------------------------------- 7) stun/root
	std::printf("== 7) movimento bloqueado (stun/root) ==\n");
	captured.clear();
	const PhysicalPosition before7 = b2->getPosition();
	p2->setMovementBlocked(true);
	CHECK(g_physics.handleInput(p2, 9, 1, 0));
	tickFor(500);
	CHECK(b2->getPosition() == before7);
	CHECK(anyFlag(FreeMoveProto::FLAG_LOCKED));
	p2->setMovementBlocked(false);
	tickFor(300);
	CHECK(b2->getPosition().x > before7.x); // destravou e andou

	// ---------------------------------------------------------------- 8) keepalive
	std::printf("== 8) sem keepalive o corpo para sozinho ==\n");
	CHECK(g_physics.handleInput(p2, 10, 1, 0));
	const int32_t k0 = b2->getPosition().x;
	tickFor(3000);
	CHECK(b2->getInputX() == 0);
	const int32_t kMoved = b2->getPosition().x - k0;
	const int64_t speedUnits = UNITS_PER_TILE * 1000 / stepMs;
	CHECK(kMoved > 0 && kMoved < speedUnits * 12 / 10); // andou ~1s, não 3s

	// ---------------------------------------------------------------- 9) limite de taxa
	std::printf("== 9) flood de input é limitado; parar nunca é descartado ==\n");
	Player* p9 = newPlayer("Flood", Position(120, 120, FLOOR_Z));
	int accepted = 0;
	for (int i = 0; i < 200; ++i) {
		if (g_physics.handleInput(p9, static_cast<uint8_t>(i), (i & 1) ? 1 : -1, 0)) ++accepted;
	}
	std::printf("aceitos=%d de 200 no mesmo milissegundo\n", accepted);
	CHECK(accepted == 20);
	CHECK(g_physics.handleInput(p9, 250, 0, 0)); // parar passa mesmo com o balde vazio

	// ---------------------------------------------------------------- 10) estados enviados
	std::printf("== 10) STATE: ack, posição e velocidade ==\n");
	captured.clear();
	Player* p10 = newPlayer("State", Position(125, 125, FLOOR_Z));
	CHECK(g_physics.handleInput(p10, 42, 0, -1));
	tickFor(250);
	CHECK(!captured.empty());
	bool ack = false, moving = false;
	for (const auto& s : captured) {
		if (s.creatureId != p10->getID()) continue;
		ack = ack || s.ackSeq == 42;
		moving = moving || (s.velY < 0 && s.velX == 0);
		CHECK(s.z == FLOOR_Z);
	}
	CHECK(ack && moving);

	// ---------------------------------------------------------------- 11) remoção/morte
	std::printf("== 11) criatura removida sai da física sem travar ==\n");
	const size_t before11 = g_physics.size();
	// Game::removeCreature(Player) grava no banco (IOLoginData); aqui reproduzimos só o trecho que
	// importa para a física: sair do tile e da lista de criaturas e ficar isRemoved().
	p10->getTile()->removeCreature(p10);
	p10->removeList();
	p10->setRemoved();
	CHECK(p10->isRemoved());
	tickFor(100);
	CHECK(g_physics.size() == before11 - 1);
	CHECK(g_physics.getBody(p10->getID()) == nullptr);

	// ---------------------------------------------------------------- 11b) colisão AABB entre criaturas (Fase 5)
	std::printf("== 11b) AABB contra outra criatura ==\n");
	g_config.setBoolean(ConfigManager::FREE_MOVEMENT, true);
	g_config.setBoolean(ConfigManager::ALLOW_WALKTHROUGH, false); // jogadores de nível baixo atravessam; aqui testamos o bloqueio
	{
		Player* a = newPlayer("BlockerA", Position(90, 95, FLOOR_Z)); // parado, sem física
		Player* b = newPlayer("MoverB", Position(90, 98, FLOOR_Z));
		CHECK(g_physics.handleInput(b, 1, 0, -1)); // norte
		const PhysicsBody* bb = g_physics.getBody(b->getID());
		CHECK(bb != nullptr);
		const Physics::Box ab = g_physics.getBox(a);
		bool overlap = false;
		for (int i = 0; i < 80 && bb; ++i) {
			if (i % 8 == 0) { CHECK(g_physics.handleInput(b, 10 + i, 0, -1)); } // keepalive (timeout de 1 s)
			tickFor(50);
			const Physics::Box m = bb->getBox();
			if (m.minX < ab.maxX && m.maxX > ab.minX && m.minY < ab.maxY && m.maxY > ab.minY) { overlap = true; }
		}
		CHECK(!overlap);
		CHECK(bb && bb->getPosition().y == ab.maxY + bb->getHalfExtentY()); // encostou exatamente na borda da caixa de A
		CHECK(b->getPosition().y == 96);          // centro ainda no tile 96, A segue no 95
		CHECK(a->getPosition() == Position(90, 95, FLOOR_Z));
		CHECK(g_physics.handleInput(b, 200, 0, 0));
		tickFor(100);

		// Ghost não bloqueia.
		Player* c = newPlayer("GhostC", Position(95, 95, FLOOR_Z));
		c->switchGhostMode();
		Player* d = newPlayer("MoverD", Position(95, 98, FLOOR_Z));
		CHECK(g_physics.handleInput(d, 1, 0, -1));
		for (int i = 0; i < 60; ++i) {
			if (i % 8 == 0) { CHECK(g_physics.handleInput(d, 10 + i, 0, -1)); }
			tickFor(50);
		}
		CHECK(d->getPosition().y < 95);
		CHECK(g_physics.handleInput(d, 200, 0, 0));
		tickFor(100);

		// Walkthrough (regra existente do TFS: alvo de nível baixo): atravessa em vez de bloquear.
		g_config.setBoolean(ConfigManager::ALLOW_WALKTHROUGH, true);
		Player* e = newPlayer("TargetE", Position(100, 95, FLOOR_Z));
		Player* f = newPlayer("MoverF", Position(100, 98, FLOOR_Z));
		CHECK(f->canWalkthroughEx(e));
		CHECK(g_physics.handleInput(f, 1, 0, -1));
		for (int i = 0; i < 60; ++i) {
			if (i % 8 == 0) { CHECK(g_physics.handleInput(f, 10 + i, 0, -1)); }
			tickFor(50);
		}
		CHECK(f->getPosition().y < 95);
		CHECK(g_physics.handleInput(f, 200, 0, 0));
		tickFor(100);
		g_config.setBoolean(ConfigManager::ALLOW_WALKTHROUGH, false);

		// Jogador com acesso (GM) nunca é bloqueado por criaturas.
		Player* g1 = newPlayer("BlockerG", Position(105, 95, FLOOR_Z));
		Player* gm = newPlayer("GM", Position(105, 98, FLOOR_Z));
		gm->setGroup(g_game.groups.getGroup(4));
		CHECK(gm->isAccessPlayer() && !gm->canWalkthroughEx(g1) == false);
		for (int i = 0; i < 60; ++i) {
			if (i == 0) { CHECK(g_physics.handleInput(gm, 1, 0, -1)); }
			if (i % 8 == 0 && i) { CHECK(g_physics.handleInput(gm, 10 + i, 0, -1)); }
			tickFor(50);
		}
		CHECK(gm->getPosition().y < 95);
		CHECK(g_physics.handleInput(gm, 200, 0, 0));
		tickFor(100);
	}

	// ---------------------------------------------------------------- 12) desligar em runtime
	std::printf("== 12) desligar o recurso em runtime solta tudo ==\n");
	g_config.setBoolean(ConfigManager::FREE_MOVEMENT, false);
	tickFor(100);
	CHECK(g_physics.size() == 0);
	const Position keep = p2->getPosition();
	tickFor(500);
	CHECK(p2->getPosition() == keep); // ninguém é mais movido pela física
	CHECK(!g_physics.handleInput(p2, 1, 1, 0));

	std::printf("\n%d verificacoes, %d falhas\n", total, fails);
	return fails == 0 ? 0 : 1;
}

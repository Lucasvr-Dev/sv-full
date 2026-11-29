// Testes da Fase 1 (compatibilidade): PhysicalPosition contra o Position REAL do servidor
// (uint16 x/y) e contra um Position com a assinatura do cliente (int32 x/y, sentinela 65535).
// Compilar a partir da raiz do servidor:
//   g++ -std=c++17 -Wall -Wextra -Werror -Isrc tests/physicalposition_compat_test.cpp -o physicalposition_compat_test
#include <cstdint>
#include <cstdlib>
#include <ostream> // position.h não é autossuficiente: no servidor quem fornece isso é o otpch.h

#include "position.h"
#include "physicalposition.h"

#include <cstdio>

using namespace Physics;

static int fails = 0, total = 0;
#define CHECK(c) do { ++total; if (!(c)) { ++fails; std::printf("FALHOU %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

// Mesma assinatura do Position do OTClient (client/src/client/position.h:31, 254-256):
// x/y int32_t, z uint8_t, construtor (int32_t, int32_t, uint8_t).
struct ClientLikePosition {
	ClientLikePosition() = default;
	ClientLikePosition(int32_t x, int32_t y, uint8_t z) : x(x), y(y), z(z) {}
	int32_t x{UINT16_MAX};
	int32_t y{UINT16_MAX};
	uint8_t z{UINT8_MAX};
	bool operator==(const ClientLikePosition& o) const { return x == o.x && y == o.y && z == o.z; }
};

int main()
{
	// --- ida e volta tile -> físico -> tile, nos cantos do mapa e em todos os andares ---
	const int coords[] = {0, 1, 100, 32767, 32768, 65534, 65535};
	for (int x : coords) {
		for (int y : coords) {
			for (int z = 0; z <= 15; ++z) {
				const Position p(static_cast<uint16_t>(x), static_cast<uint16_t>(y), static_cast<uint8_t>(z));
				const PhysicalPosition w = PhysicalPosition::fromTile(p);
				CHECK(w.isInsideMap());
				CHECK(w.isCenteredInTile());
				CHECK(w.toTile<Position>() == p);

				const ClientLikePosition c(x, y, static_cast<uint8_t>(z));
				CHECK(PhysicalPosition::fromTile(c) == w);
				CHECK(w.toTile<ClientLikePosition>() == c);
			}
		}
	}

	// --- bordas do tile: offset 0 e 2047 continuam no tile; 1 unidade além muda de tile ---
	{
		const Position p(100, 200, 7);
		const PhysicalPosition lo = PhysicalPosition::fromTile(p, 0, 0);
		const PhysicalPosition hi = PhysicalPosition::fromTile(p, UNITS_PER_TILE - 1, UNITS_PER_TILE - 1);
		CHECK(lo.toTile<Position>() == p);
		CHECK(hi.toTile<Position>() == p);
		CHECK(PhysicalPosition(hi.x + 1, hi.y, hi.z).toTile<Position>() == Position(101, 200, 7));
		CHECK(PhysicalPosition(lo.x - 1, lo.y, lo.z).toTile<Position>() == Position(99, 200, 7));
		CHECK(PhysicalPosition(hi.x, hi.y + 1, hi.z).toTile<Position>() == Position(100, 201, 7));
		CHECK(PhysicalPosition(lo.x, lo.y - 1, lo.z).toTile<Position>() == Position(100, 199, 7));
	}

	// --- limites do mapa: último ponto válido e primeiro inválido em cada eixo ---
	{
		const PhysicalPosition maxOk(MAX_WORLD_UNITS, MAX_WORLD_UNITS, 0);
		CHECK(maxOk.isInsideMap());
		CHECK(maxOk.toTile<Position>() == Position(65535, 65535, 0));
		CHECK(!PhysicalPosition(MAX_WORLD_UNITS + 1, 0, 0).isInsideMap());
		CHECK(!PhysicalPosition(0, MAX_WORLD_UNITS + 1, 0).isInsideMap());
		CHECK(!PhysicalPosition(-1, 0, 0).isInsideMap());
		CHECK(!PhysicalPosition(0, -1, 0).isInsideMap());
		// MAX_WORLD_UNITS + 1 = 2^27 cabe em int32 (sem overflow na soma).
		CHECK(static_cast<int64_t>(MAX_WORLD_UNITS) + 1 == (static_cast<int64_t>(1) << 27));
	}

	// --- a distância em tiles do Position legado bate com a física quando ambos estão centrados ---
	{
		const Position a(1000, 1000, 7);
		const Position b(1003, 996, 7);
		const PhysicalPosition wa = PhysicalPosition::fromTile(a);
		const PhysicalPosition wb = PhysicalPosition::fromTile(b);
		CHECK(distanceSquared(wa, wb) == static_cast<int64_t>(Position::getDistanceX(a, b)) * UNITS_PER_TILE * Position::getDistanceX(a, b) * UNITS_PER_TILE
		                                  + static_cast<int64_t>(Position::getDistanceY(a, b)) * UNITS_PER_TILE * Position::getDistanceY(a, b) * UNITS_PER_TILE);
	}

	// --- distanceSquared no maior caso possível não estoura int64 ---
	{
		const PhysicalPosition a(0, 0, 0);
		const PhysicalPosition b(MAX_WORLD_UNITS, MAX_WORLD_UNITS, 0);
		const int64_t d2 = distanceSquared(a, b);
		CHECK(d2 > 0);
		CHECK(d2 == 2 * static_cast<int64_t>(MAX_WORLD_UNITS) * MAX_WORLD_UNITS);
	}

	// --- quantização de rede: 1 byte por eixo em 1/8 px ---
	for (int off = 0; off < UNITS_PER_TILE; ++off) {
		const int back = netToOffset(offsetToNet(off));
		CHECK(back <= off && off - back < NET_OFFSET_STEP); // erro máximo < 8 unidades = 1/8 px
	}
	CHECK(netToOffset(offsetToNet(TILE_CENTER)) == TILE_CENTER); // o centro é exato
	CHECK(offsetToNet(UNITS_PER_TILE - 1) == 255);                // cabe em u8

	// --- posição inválida do cliente (sentinela 65535/65535/255) ---
	{
		const ClientLikePosition invalid;
		const PhysicalPosition w = PhysicalPosition::fromTile(invalid);
		CHECK(w.z == 255); // o chamador deve checar z <= 15 (MAX_FLOOR) antes de usar
	}

	std::printf("%d verificacoes, %d falhas\n", total, fails);
	return fails == 0 ? 0 : 1;
}

# AUDIT — diagnóstico dos sistemas existentes (Fase 0)

Commit auditado: `f6a486b`. Servidor: `projeto-otserver/server` (TFS 1.4.2, cliente 10.98). Cliente: `projeto-otserver/client` (OTClient Redemption, C++20).
Referências no formato `arquivo:linha` valem para esse commit.

## Servidor — fluxo de caminhada
1. `ProtocolGame::parsePacket` (`protocolgame.cpp:573-815`): `0x65..0x68` -> `Game::playerMove`; `0x64` -> `parseAutoWalk` (`:1083`).
2. `Game::playerMove` (`game.cpp:1851`): recusa se `isMovementBlocked()`; senão `Creature::startAutoWalk(dir)` (`creature.cpp:256`).
3. `Creature::addEventWalk` (`creature.cpp:281`): um único `eventWalk` por criatura no scheduler; `onWalk` (`:182`) chama `Game::internalMoveCreature` (`game.cpp:702`, `:748`).
4. `internalMoveCreature(Tile&)`: `Tile::queryAdd` -> `Map::moveCreature` -> `queryDestination` em laço (escadas/teleportes).
5. Duração do passo: `Creature::getStepDuration` (`creature.cpp:1381`); diagonal x3 (`:1372`).
6. Parada: `Player::stopWalk` só liga `cancelNextWalk` (`player.cpp:3335`); `stopEventWalk` (`creature.cpp:306`).
7. `Player::onWalk` (`player.cpp:1275`) zera `setNextActionTask` e empurra `nextAction` por um passo.

## Servidor — habilidades e combate
- `Game::playerSay` (`game.cpp:3474`) -> `Spells::playerSaySpell` (`spells.cpp:30`) -> `InstantSpell::playerCastInstant` (`:862`) -> `Spell::playerSpellCheck` (`:553`).
- `spells.cpp` e `weapons.cpp` NÃO consultam estado de walking (grep `walk|nextStep|lastStep` sem resultado). Travas: `isActionLocked` (`:559`), cooldowns (`:588`), alcance/visão `canThrowSpell` (`:998`).
- AoE por matriz de tiles: `getCombatArea` (`combat.cpp:80`), `doAreaCombat` (`:920`) itera `tile->getCreatures()` (`:975-985`). Quem leva dano = quem está num tile da matriz.
- Lua: `Combat`/`createCombatArea` (`luascript.cpp:1023`, `2744-2760`).

## Servidor — rede
- Entrada: `0x14`..`0xF9`; `0xEA` livre. Saída: `0x4E` não usado. Extended opcode nativo: `0x32` (`protocolgame.cpp:579`).
- Limite de pacotes: `connection.cpp:129` (média desde a conexão). `NetworkMessage::MAX_BODY_LENGTH`: `networkmessage.h:27`.

## Cliente
- Posição: `Position` int32 x/y, sentinela 65535 (`position.h:254-256`).
- Caminhada: `Creature::walk` (`creature.cpp:490`), `updateWalkOffset` (`:700`, só 0..32 px, um passo por vez), `updateWalk` (`:773`), `terminateWalk` (`:797`).
- Jogador local: `LocalPlayer::canWalk` (`localplayer.cpp:38`), `preWalk` (`:81`), `cancelWalk` (`:146`).
- Mouse -> tile: `MapView::getPosition` (`mapview.cpp:674-709`), sem sub-tile. Câmera: `getCameraPosition` (`:941`).
- Teclado: `modules/game_walk/walk.lua` (`walk` `:76`, `smartWalk` `:144`).
- Opcodes: `0x4E` (78) não existe em `GameServerOpcodes`; `0xEA` (234) não existe em `ClientOpcodes` (existe só como `GameServerSendShowDescription`, sentido oposto).

## Estado do código "Free Movement" pré-existente (verificado na Fase 0)
| Item | Estado |
|---|---|
| Núcleos puros (`physicalposition.h`, `physicsbody`, `freemoveprotocol.h`, `freemovepolicy.h`, `freemoveinput.h`, `freemoverender.h`) | existem, testes passam |
| `physicssystem.cpp` | NÃO compila: usa `Player::supportsFreeMove()` e `sendFreeMoveState()`, inexistentes (`:153-154`) |
| CMake do servidor | não lista nenhum arquivo físico |
| `case 0xEA` no `parsePacket` | ausente |
| `freeMovement` em `config.lua`/`config.lua.dist` | ausente |
| Cliente: `freemoveprotocol.h` | ausente até a Fase 1 (copiado na Fase 1) |
| Cliente: `freemoveinput.h`/`freemoverender.h` | não incluídos em nenhum `.cpp`/módulo |

## Pendências de investigação (ainda não lidas)
`Tile::queryAdd` por dentro; A* (`Map::getPathMatching`, `map.cpp:645`); Monster/Npc walking; `Teleport::onStepIn`; scripts de spell em `data/spells`; `MapView::drawFloor`/`updateVisibleTiles`/zoom/resize; hotkeys e actionbar; atributos de colisão em `ItemType` e carga de mapa.

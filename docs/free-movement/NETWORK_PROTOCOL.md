# NETWORK_PROTOCOL

Fonte da especificação atual: `projeto-otserver/client/src/client/FREEMOVE_PROTOCOL.md` e `freemoveprotocol.h` (cópias idênticas em `server/src/` e `client/src/client/` desde a Fase 1).

Resumo: `0xEA` cliente->servidor (`HELLO` 3 B, `INPUT` 4 B); `0x4E` servidor->cliente (`CONFIG` 8 B, `STATE` 19 B). Little-endian; `STATE` = tile u16 x2, z u8, offset 1/8 px u8 x2, velocidade i16 px/s x2, flags, ackSeq.

Verificado na Fase 0: `0xEA` livre na entrada do servidor e do cliente; `0x4E` livre na saída do servidor e no cliente.

## Estado após a Fase 3 (lado do SERVIDOR; o cliente é a Fase 4)

Ligado em `ProtocolGame`:
- Entrada: `parsePacket` -> `case 0xEA` -> `ProtocolGame::parseFreeMove` (lê o subtipo, valida com `readHello`/`readInput`, enfileira `Game::playerFreeMoveHello` / `Game::playerFreeMoveInput` no dispatcher). Com `freeMovement=false` o pacote é descartado ANTES de enfileirar qualquer tarefa.
- Saída: `ProtocolGame::sendFreeMoveConfig` / `sendFreeMoveState` (0x4E) via `writeToOutputBuffer`. Os adaptadores NetworkMessage<->contrato estão em `server/src/freemovenet.h` (um só, usado pelo servidor e pelos testes).
- Handshake: o cliente envia HELLO(versão); o servidor SEMPRE responde CONFIG (o cliente compara `config.version`), mas só marca `Player::supportsFreeMove()` se `versão == CONTRACT_VERSION` e `freeMovement=true`. INPUT sem HELLO válido é ignorado.
- Entrega de STATE: sink padrão do `PhysicsSystem` envia a todo jogador que VÊ a criatura, fez HELLO válido e tem o recurso ligado (inclui o próprio dono).
- Walking legado: com `supportsFreeMove()` verdadeiro, passos 0x65-0x68/0x6A-0x6D (`Game::playerMove`) e auto-walk 0x64 (`Game::playerAutoWalk`) respondem `sendCancelWalk` (0xB5) e não movem. Sem HELLO válido nada muda (caminho legado intacto).
- Pacote truncado, direção inválida (bits sobrando / valor 3) ou subtipo desconhecido: ignorado, sem efeito e sem resposta.

Testes: `server/tests/freemove_netmessage_test.cpp` (bytes exatos), `server/tests/freemove_network_test.cpp` (ProtocolGame e Game reais; ver PROGRESS.md).

## Lado do CLIENTE (Fase 4)

- `Proto::ClientFreeMove = 234 (0xEA)` e `Proto::GameServerFreeMove = 78 (0x4E)` em `client/src/client/protocolcodes.h` (ambos livres no cliente; 0xEA livre também no servidor).
- Envio: `ProtocolGame::sendFreeMoveHello()` (no `Game::processGameStart`) e `sendFreeMoveInput()`; adaptadores em `client/src/client/freemovenet.h`.
- Recebimento: `ProtocolGame::parseFreeMove` -> `Game::processFreeMoveConfig` / `processFreeMoveState` -> `Creature::onFreeMoveState`. Os `read*` consomem o pacote inteiro antes de validar (pacote inválido não desalinha o fluxo); subtipo desconhecido lança e o `catch` de `parseMessage` desconecta.
- INPUT: `g_game.setFreeMoveDirection(dx, dy)` (Lua) -> `FreeMove::InputSender` (mudança imediata respeitando 50 ms; keepalive a cada 250 ms; ciclo de 50 ms no `Game` reenvia mudanças represadas). Morto envia parar.
- Lua: `g_game.isFreeMoveEnabled()`, `g_game.setFreeMoveDirection(dx, dy)`, callback global `g_game.onFreeMoveEnabled`.
- Rede in-game limitada: o INPUT respeita o balde do servidor (20/s) e o limite geral de pacotes/s do servidor; mashing de teclas junto com outros pacotes frequentes pode se aproximar dele (NÃO medido).


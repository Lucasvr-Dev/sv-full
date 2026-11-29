# PROGRESS

## Fase 0 — Auditoria (concluída)
Relatório entregue e aprovado. Ver AUDIT.md. Achado: o repositório já continha núcleos das Fases 1-3, sem integração (servidor não compila essa parte; nada no CMake; sem `case 0xEA`).

## Fase 1 — Physical Position (concluída)
**Implementado**
- `server/tests/physicalposition_compat_test.cpp`: `PhysicalPosition` contra o `Position` REAL do servidor (uint16) e contra um `Position` com a assinatura do cliente (int32, sentinela 65535).
- `client/src/client/freemoveprotocol.h`: cópia idêntica à do servidor (estava ausente).
- `tools/run_freemove_tests.sh`: roda todos os testes autônomos, com `--sanitize`.
- `client/src/client/FREEMOVE_PROTOCOL.md`: aviso de estado corrigido.
- `physicalposition.h` NÃO foi alterado: nenhum defeito encontrado.

**Decisões**: D1, D2, D3 (TECHNICAL_DECISIONS.md).

**Testes**
- Executados e aprovados: 8 executáveis (`tools/run_freemove_tests.sh`), também sob UBSan+ASan; compat também com `g++ -std=c++20` e `clang++`.
- Não executados: `freemove_netmessage_test` (precisa do engine), compilação do OTClient completo, Position REAL do cliente (`client/src/client/position.h` puxa o framework; testado só com stand-in de mesma assinatura). (O servidor completo foi compilado depois; ver 'Ambiente de build'.)
- Reprovados: nenhum.

**Problemas conhecidos**
- `server/src/position.h` não é autossuficiente (precisa de `<ostream>`/`<cstdlib>` antes; o PCH cobre isso no build real).
- Em `toTile<>`, coordenadas negativas viram wrap em `uint16`; o chamador deve checar `isInsideMap()` (o `PhysicsBody` já trata fora do mapa como bloqueado).
- Posição inválida do cliente vira `z == 255`; checar `z <= 15`.
- Nada comitado: o ambiente só tem leitura do GitHub.

**Próxima etapa**: Fase 2 (integração do `PhysicsSystem` ao servidor).

## Ambiente de build (sandbox) — baseline sem alterações
Dependências instaladas via apt: Boost 1.83 (date_time, system, filesystem, iostreams), Crypto++, fmt 9.1, libmariadb-dev, pugixml, LuaJIT, ninja.
- **Servidor base (commit f6a486b, sem alterações): COMPILA e LINKA** (`ninja`, 63/63 alvos, 0 falhas, Debug, g++ 13.3, binário `tfs` ~58 MB). Executado: compilação. NÃO executado: o servidor não foi iniciado (sem banco de dados nem mapa).
- Ajuste só de ambiente (fora do repositório): o código inclui `<mysql/mysql.h>` e o pacote MariaDB instala em `/usr/include/mariadb`; resolvido com um diretório `shim/mysql -> /usr/include/mariadb` passado em `CMAKE_CXX_FLAGS`. Nenhum arquivo do repositório foi mudado para isso.
- Confirmado por compilação: `physicsbody.cpp` compila; `physicssystem.cpp` falha com exatamente 2 erros (`Player::supportsFreeMove` e `Player::sendFreeMoveState` inexistentes, linhas 153-154).
- `walk_lua_test.lua` (agora executável com luajit) FALHA: espera um `walk.lua` com modo free-move (`state.dirCalls`), e `modules/game_walk/walk.lua` deste repositório não o tem. Falha conhecida até a Fase 4; o script a marca como tal.
- OTClient completo ainda não compilado (não instaladas as dependências do cliente: vcpkg/SDL, etc.).

## Fase 2 — Server-side movement (concluída para o escopo do servidor)

**Diagnóstico (antes):** `physicssystem.cpp` não compilava (2 erros), não estava no CMake, não havia chave de configuração e nunca tinha rodado contra o engine.

**Implementado**
- `src/CMakeLists.txt`: `physicsbody.cpp` e `physicssystem.cpp`.
- `configmanager.h/.cpp` + `config.lua.dist`: chave `freeMovement` (padrão `false`), `ConfigManager::FREE_MOVEMENT`.
- `physicssystem.h/.cpp`: `StateSink` (a Fase 3 registra o envio de rede), relógio injetável (`setClock`), `size()`, `isFeatureEnabled()`; `enable()`/`handleInput()` recusam com o recurso desligado; `tick()` esvazia o sistema se o recurso for desligado em runtime; removidas as chamadas inexistentes `supportsFreeMove`/`sendFreeMoveState`.
- `server/tests/physicssystem_engine_test.cpp` + `tools/run_engine_tests.sh`: teste de integração com o engine REAL (Game, Map, Tile, Player, `items.otb`), mapa em memória, relógio falso, ticks manuais.
- Nenhum arquivo legado alterado (`game.cpp`, `creature.cpp`, `player.cpp`, `protocolgame.cpp` intactos). Nada no servidor chama `g_physics` ainda.

**Testes**
- Executados e aprovados: servidor completo compila e linka (37/37, Debug); `physicssystem_engine_test`: 331 verificações, 0 falhas; testes autônomos: 8 aprovados.
- O teste de integração cobre: flag desligada (física inerte + walking legado intacto); velocidade igual à do walking legado (20476 de ~20480 unidades em 10 tiles de tempo, `getStepDuration`=550 ms); posições sub-tile; parada fora do centro sem snapping; diagonal normalizada (razão 0,9998); parede real (caixa encosta exatamente na borda, nunca a invade) e deslize; ressincronização após teleporte externo; stun/root; parada por falta de keepalive; limite de taxa (20 de 200; parar nunca é descartado); STATE com ack/velocidade; criatura removida; desligar em runtime.
- Teste de mutação: diagonal sem normalização e terreno sem bloqueio foram detectados pelo teste; arquivo restaurado.
- Reprovados: nenhum (as 5 falhas da primeira execução eram erro do teste: faltava o keepalive de 250 ms que o cliente enviará).
- NÃO executados / NÃO cobertos: servidor iniciado de verdade (sem banco/mapa); clientes reais e rede (Fase 3); Monster/NPC sob a física (só `Player` testado); travessia de escada/teleporte pelo próprio movimento (`RELOCATED` via `onCenterCross`; só o teleporte externo foi testado); remoção real via `Game::removeCreature(Player)` (usa o banco; o teste reproduz só o trecho relevante); colisão criatura-criatura e AABB de itens (Fase 5); desempenho/memória com muitas criaturas (Fase 10); build Release/LTO; sanitizers no teste de engine; OTClient completo.

**Problemas conhecidos / observações**
- Com a física ativa e um clique legado (walking tile a tile) ao mesmo tempo, a física ressincroniza e marca TELEPORT (comportamento seguro, mas a política de bloquear o walking legado enquanto a física controla é decisão da Fase 3).
- Ninguém liga a física ainda: sem a Fase 3 (HELLO/0xEA) ou uma API Lua não há como mover uma criatura pela física em um servidor rodando.
- `getStepDuration` neste servidor deu 550 ms para um `Player` novo com vocação 1 (velocidade vinda de `vocations.xml`); a física usa o mesmo valor, então acompanha qualquer ajuste de velocidade.

**Próxima etapa:** Fase 3 (protocolo): `Player::supportsFreeMove`/`sendFreeMoveState`, `case 0xEA` em `ProtocolGame::parsePacket`, handshake HELLO/CONFIG, registro do `StateSink`, política para o walking legado.


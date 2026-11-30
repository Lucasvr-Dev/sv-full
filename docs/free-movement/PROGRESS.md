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


## Fase 3 — Protocolo de rede (lado do SERVIDOR concluído; cliente é a Fase 4)

**Diagnóstico (antes):** o contrato (`freemoveprotocol.h`) existia e estava testado só em serialização; nada em `ProtocolGame` o usava; o `PhysicsSystem` não tinha como entregar STATEs.

**Implementado** (todo o caminho novo fica inerte com `freeMovement=false`)
- `server/src/freemovenet.h` (novo): adaptadores NetworkMessage<->contrato, usados pelo servidor e pelos testes.
- `protocolgame.h/.cpp`: `case 0xEA` -> `parseFreeMove`; `sendFreeMoveConfig/State` (0x4E). `release()` chama `Player::resetFreeMoveSession()`; `connect()` também (esta chamada foi só revisada, ver abaixo).
- `game.h/.cpp`: `playerFreeMoveHello` (responde CONFIG; marca o modo só se a versão bater), `playerFreeMoveInput` (exige HELLO válido, cancela walking legado ao entrar no modo, `resetIdleTime`, repassa ao `PhysicsSystem`); `playerMove` e `playerAutoWalk` recusam com `sendCancelWalk` quando `supportsFreeMove()`.
- `player.h/.cpp`: `supportsFreeMove()`, `setFreeMoveHello`, `sendFreeMoveConfig/State`, `resetFreeMoveSession()`.
- `physicssystem.h/.cpp`: construtor com sink padrão = envio de rede aos espectadores com HELLO válido.
- `player.h` ganhou `friend struct FreeMoveTestAccess` (só para os testes injetarem pacotes).
- Contrato: só os comentários de caminho (stale `sev-c/`/`cli-c/`) corrigidos, idênticos nos dois lados (`cmp`).
- Merge de `main` (party rework, PR #8) feito nesta branch: 0 conflitos; build completo e os 331 testes da Fase 2 passaram contra o resultado.

**Defeito encontrado e corrigido durante a validação:** `freeMoveHello` persistia no objeto `Player` depois da desconexão; um cliente seguinte sem HELLO herdaria o modo (walking legado recusado, 0x4E que ele não entende). Agora é zerado em `release()`/`connect()`.

**Testes**
- Executados e aprovados: servidor completo compila (Debug); `freemove_network_test` **48 verificações, 0 falhas** (ProtocolGame e Game reais, Dispatcher real em outra thread); `freemove_netmessage_test` 9/0 (agora com os adaptadores reais); `physicssystem_engine_test` 331/0 (sem regressão); testes autônomos 8 aprovados.
- O que o teste de rede cobre: flag desligada ignora HELLO/INPUT; INPUT sem HELLO ignorado; HELLO de versão errada recebe CONFIG mas não ativa; CONFIG com 8 bytes e valores certos; INPUT move e STATE chega com ack/velocidade a quem vê e fez HELLO, e a NINGUÉM mais (sem HELLO, fora da visão); passo legado (0x68) e auto-walk (0x64) recusados com 0xB5 e sem mover; controle: sem HELLO o legado anda; 7 pacotes malformados sem efeito e sem resposta; flood de 500 INPUTs; cliente desconectado durante a física; HELLO não herdado após `release()`; desligar a flag em runtime.
- Teste de mutação (8 defeitos introduzidos um a um): 8 detectados (walking legado aceito, STATE a quem não fez HELLO, INPUT sem HELLO, HELLO de qualquer versão, eixos trocados, flag ignorada, leitor sem validação, `release()` sem reset). O M1 SOBREVIVEU na primeira versão do teste (os dois pacotes legados eram enviados juntos e um mascarava o outro); o teste foi corrigido e o M1 passou a ser detectado. Fontes restauradas e conferidas.
- Reprovados: nenhum no código final. Duas rodadas intermediárias falharam por erro do TESTE (jogadores sem `group`; vizinho no caminho de A) e uma por rodar o teste com objetos ainda mutados.
- NÃO executados / NÃO cobertos: socket real, XTEA e `Connection` (os pacotes entram em `parsePacket`, já descriptografados); `ProtocolGame::connect()` (exige `Connection` real; só chama a mesma `resetFreeMoveSession`, revisada mas não executada); `Game::removeCreature(Player)`/logout real; efeito do `resetIdleTime` (sem teste); direções diagonais legadas 0x6A-0x6D individualmente (passam pelo mesmo `playerMove`); Monster/NPC; interação com o party (só merge+build+Fase 2); OTClient (Fase 4); sanitizers neste teste; build Release/LTO; servidor iniciado de verdade com banco e mapa.

**Problemas conhecidos / decisões para você**
- Follow/attack server-side ainda usam walking legado: com o modo físico ativo, um jogador que "segue" alguém não anda (Fase 9). Decisão D14 registrada.
- STATE é enviado a quem vê a criatura; para jogadores novos entrando na visão não há "STATE inicial" enquanto o alvo está parado no centro (só o `add creature` legado). A Fase 4/5 decide se isso exige um envio ao entrar na visão.
- O `walk_lua_test` continua como falha conhecida (Fase 4).

**Próxima etapa:** Fase 4 (OTClient: HELLO/INPUT/STATE, predição, renderização sub-tile, `walk.lua` em modo free-move). Aguardo sua aprovação.

## Fase 4 — OTClient (lado do CLIENTE)

**Diagnóstico (antes):** o cliente tinha só lógica pura com testes (`freemoveinput.h`, `freemoverender.h`, contrato) e um teste Lua que definia a API esperada de `walk.lua`; nenhum gancho em C++ (protocolo, `Game`, `Creature`) e `walk_lua_test` era falha conhecida.

**Implementado**
- Protocolo: opcodes, `freemovenet.h`, `sendFreeMoveHello/Input`, `parseFreeMove`.
- `Game`: estado do modo (liga só com CONFIG compatível), `setFreeMoveDirection`, ciclo de INPUT/keepalive, `processFreeMoveState`; `walk/forceWalk/autoWalk` viram no-op em modo livre.
- `Creature`: `onFreeMoveState`, `updateFreeMove` (por frame; câmera, `updateWalkingTile`, animação de pernas, direção por velocidade), `terminateFreeMove`, `isWalking()` inclui o modo livre; `walk`/`stopWalk`/`onAppear` ajustados para não animar passo legado por cima.
- `walk.lua`: teclas seguradas -> soma de vetores -> `setFreeMoveDirection`; repetição de tecla não agenda passo; virar não altera movimento; perder foco manda parar; modo clássico intacto.
- `freemoverender.h`: `worldPxFromState`, `centerOffsetPx` (conversão testável).
- `tools/check_client_syntax.sh`: portão de compilação reproduzível.

**Testes**
- Executados e aprovados: `walk_lua_test` **17/0** (era falha conhecida); `freemoverender` 52/0 (inclui a conversão nova); demais autônomos (8) iguais; suíte autônoma completa **9/9, também com UBSan+ASan**; `check_client_syntax.sh`: **10/10 unidades compilam** (somente sintaxe/tipos). O mesmo portão, antes de eu corrigir, pegou 3 erros reais meus (tipo do evento, include faltando).
- Mutation testing do `walk.lua`: 5 de 6 mutantes detectados. O L2 (virar alterar a direção de movimento em modo livre) SOBREVIVEU: `changeWalkDir` só toca estado do caminho clássico, não observável pela interface do teste. Tratei como praticamente equivalente; não forcei um teste artificial.
- Falhas intermediárias do meu teste: `Position` inexistente no teste autônomo; `offY` herdado de outro caso. Nenhuma no código final.
- **NÃO executado / NÃO verificado:** o cliente NUNCA foi compilado por inteiro, linkado nem rodado; nada foi visto na tela. Portanto NÃO está verificado: o desenho sub-tile e a ordem de desenho (z-order) na tela; a câmera seguindo o offset; a animação de pernas; a interação real com `Tile::draw`/`updateWalkingTile`; o HELLO/CONFIG/INPUT/STATE ponta a ponta cliente<->servidor; a tolerância a ping alto; o `-fsyntax-only` não prova linkagem nem runtime. Também sem teste: C++ do `Creature`/`Game` (só compilação), flood de teclas contra o limite de pacotes/s do servidor, e o efeito de `isWalking()` em outros chamadores (`mapview.cpp:522` e Lua).

**Problemas conhecidos**
- Auto-walk (clique para andar), joystick e qualquer módulo que chame `g_game.walk/autoWalk` não funcionam em modo livre até a Fase 9 (D20).
- Sem predição: latência de entrada visível (D19).
- Se o servidor desligar `freeMovement` em runtime depois do HELLO, o cliente continua em modo livre e o personagem não anda até relogar (não há mensagem de "desligado").
- Monster/NPC seguem no caminho legado.

**Próxima etapa:** Fase 5 (motor de colisão: AABB contra itens/criaturas, não só por tile). Antes disso recomendo UM teste de verdade no jogo (compilar o cliente completo no seu ambiente, `freeMovement = true`) porque a validação visual da Fase 4 ainda não existe. Aguardo sua aprovação.


## Fase 5 — Motor de colisão (AABB contra criaturas, broadphase, slide, anti-stuck)

**Diagnóstico (antes):** a física só colidia com TERRENO por tile (`isTileBlocked`) e com a regra do centro (`queryAdd` ao cruzar o centro do tile). Criaturas só bloqueavam pelo `queryAdd` no instante em que o CENTRO tentava entrar no tile delas: duas caixas podiam se sobrepor em quase meio tile.

**Implementado**
- `physicsbody.h/.cpp`: `Physics::Box` ([min,max) em unidades), `ICollisionWorld::collectObstacles(region, z, out)` (padrão: nenhum), `PhysicsBody::getBox()`, `clipToObstacles`. A cada `update` o corpo pede ao mundo os obstáculos da região varrida (caixa antes ∪ depois do deslocamento) e `moveAxis` recorta cada eixo: obstáculo à frente => para exatamente na borda; sobreposição já existente => só permite mover para LONGE do centro do obstáculo (anti-stuck, sempre dá para se separar; centros iguais podem se separar); toque transversal não bloqueia; slide por eixo (já existia) continua valendo.
- `physicssystem.h/.cpp`: `PhysicsSystem::getBox(creature)` (caixa do corpo, ou caixa padrão no centro do tile para quem não tem corpo); `TileCollisionWorld::collectObstacles` varre os tiles da região (± meio tile), ignora a si mesmo, ghost e quem `canWalkthroughEx` libera.
- A regra do centro (`queryAdd`) foi MANTIDA como árbitro final da troca de tile.

**Testes**
- Executados e aprovados: `physicsbody` **71/0** (era 41; novos: parada na borda, slide, toque transversal, anti-stuck nos dois sentidos, centros iguais, overshoot de 1 unidade nos dois sentidos, região de varredura, passeio aleatório 20 000 passos sem aprofundar sobreposição, determinismo); também com UBSan+ASan. `physicssystem_engine_test` **382/0** (novo 11b: jogador real bloqueado por outro jogador na borda exata da caixa, ghost não bloqueia, walkthrough de nível baixo atravessa, GM atravessa). `freemove_network_test` 48/0, `freemove_netmessage_test` 9/0, suíte autônoma 9/9.
- Mutation testing: 8 mutantes em `clipToObstacles` — 2 sobreviveram na 1a rodada (toque transversal por causa de um fake que filtrava de menos; centro igual no sentido negativo; off-by-one de 1 unidade), corrigi os testes e hoje só sobrevive o equivalente (`<=` em vez de `<` na detecção de sobreposição por eixo: tocar e ir em direção resulta na mesma posição). 3 mutantes em `collectObstacles`: ghost e walkthrough mortos; o `if (mover->isAccessPlayer()) return` é EQUIVALENTE (`canWalkthroughEx` já libera GM).
- Falhas intermediárias do meu teste (nenhuma no código final): o INPUT expira em 1 s sem keepalive (o corpo parou sozinho), e jogadores de nível baixo atravessam por `allowWalkthrough` (o teste de bloqueio desliga a opção).
- **NÃO executado / NÃO verificado:** Monster/NPC sob física (só Player move); AABB de ITENS (item continua bloqueando por tile inteiro, como no TFS); escadas/teleports/mudança de andar pelo movimento próprio; `Game::removeCreature` real (só o trecho equivalente); custo em CPU com muitas criaturas (Fase 10); o cliente (sem predição de colisão, D19 segue valendo); `canWalkthrough` com estado (a versão pura `canWalkthroughEx` é mais permissiva, D27).

**Problemas conhecidos**
- O corpo de uma criatura sem física é uma caixa padrão no centro do tile: criaturas grandes/hitbox customizada só na Fase 7.
- Duas criaturas em movimento: a colisão usa a posição do tick corrente de cada uma (ordem de iteração define quem "chega primeiro"); sem ressincronização especial.
- Alteração do skillanimation do usuário (flicker) ainda não foi commitada; revalidar conflito quando for.

**Próxima etapa:** Fase 6 (casting independente do movimento). Aguardo sua aprovação.

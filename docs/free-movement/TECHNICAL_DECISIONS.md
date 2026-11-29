# TECHNICAL_DECISIONS

| # | Decisão | Alternativas | Justificativa | Status |
|---|---|---|---|---|
| D1 | Aproveitar os núcleos puros pré-existentes; tratar a integração como não feita | refazer tudo | núcleos têm testes e coerência; integração não compila | aprovada pelo usuário |
| D2 | Posição física em ponto fixo int32, 1 tile = 2048 | float; pixels absolutos; tile+offset puro | determinismo, sem drift, cabe em int32 (2^27 máx), conversão por shift | validada na Fase 1 |
| D3 | Tile lógico = tile que contém o centro | tile de origem do passo | legado (itens, teleports, scripts) continua válido | adotada |
| D4 | Rede: input (direção) + posição/velocidade do servidor | snapshots completos; só input | menor banda; servidor autoritativo; cliente extrapola | adotada, a validar na Fase 3 |
| D5 | Opcodes `0xEA` / `0x4E` | canal estendido `0x32` | ambos verificados livres; `0xEA`/`0x4E` evitam parse de string | adotada (usuário pode revisar) |
| D6 | Colisão: primeiro por tile (reuso de `queryAdd`), depois AABB | AABB direto | menor risco incremental | planejada |
| D7 | `freeMovement=false` por padrão | ligado | não quebrar o servidor em produção | planejada |
| D8 | `PhysicsSystem` entrega STATEs por um `StateSink` (std::function), não chamando `Player::sendFreeMoveState` | implementar `Player::supportsFreeMove/sendFreeMoveState` já na Fase 2 | mantém a Fase 2 sem depender de `ProtocolGame` (rede é Fase 3) e torna o sistema testável; a Fase 3 registra o sink | adotada (Fase 2) |
| D9 | Relógio injetável (`setClock`) e `tick()` manual nos testes | `OTSYS_TIME()` fixo | simulação determinística, sem threads nem sleeps | adotada (Fase 2) |
| D10 | Recurso protegido por `freeMovement` (config.lua, padrão `false`): `enable()`/`handleInput()` recusam e o `tick()` solta tudo se for desligado em runtime | só confiar que ninguém chama | garante o critério "flag desligada = legado" mesmo com chamadas indevidas | adotada (Fase 2) |
| D11 | Física NÃO chama `Player::onWalk`/`nextAction`: mover pela física não atrasa magias | reaproveitar o walking legado | requisito "casting durante o movimento" (spells não consultam walking, ver AUDIT.md) | adotada (Fase 2) |
| D12 | `freemovenet.h`: adaptadores NetworkMessage<->contrato num header único | duplicar em protocolgame.cpp e nos testes | o teste exercita exatamente o código do servidor; remove a duplicação que existia em `freemove_netmessage_test.cpp` | adotada (Fase 3) |
| D13 | O servidor responde CONFIG a qualquer HELLO (com `freeMovement=true`) mas só ativa o modo se a versão bater | recusar HELLO de versão errada em silêncio | o cliente precisa do CONFIG para saber a versão do servidor e cair no modo legado de forma explícita | adotada (Fase 3) |
| D14 | Com o modo físico ativo, o walking legado (0x65-0x6D, 0x64) é recusado com `sendCancelWalk` | deixar a física ressincronizar (TELEPORT) a cada clique legado | evita brigar com a física e dá ao cliente um sinal claro; sem HELLO nada muda. Follow/attack server-side ainda usam walking legado: Fase 9 | adotada (Fase 3), a revisar na Fase 9 |
| D15 | Sink padrão enviado no construtor de `PhysicsSystem` (rede); testes podem substituir | registrar o sink em `Game::start` | zero ordem de inicialização a respeitar; a Fase 2 continua testável com sink próprio | adotada (Fase 3) |
| D16 | `Game::playerFreeMoveInput` chama `resetIdleTime()` quando há direção | ignorar | andar pelo modo físico é atividade; sem isto o kick por inatividade expulsaria quem só anda | adotada (Fase 3) |

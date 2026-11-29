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

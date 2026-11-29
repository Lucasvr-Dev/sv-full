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

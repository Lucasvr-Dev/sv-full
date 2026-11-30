# ARCHITECTURE — Free Movement (recomendada)

Princípio: o mapa continua tile-based; acrescenta-se uma camada física contínua e autoritativa. `Position` legado = tile que contém o CENTRO da criatura.

## Conceitos
| Conceito | Representação | Dono |
|---|---|---|
| Logical Position | `Position` (legado) | servidor/cliente (inalterado) |
| Physical Position | `Physics::PhysicalPosition` int32, 1 tile = 2048 unidades (1 px = 64) | servidor (verdade) |
| Velocity | unidades/s, calculada pelo servidor a partir de `getStepDuration()` | servidor |
| Movement Input | direção (dirX, dirY em -1..1) | cliente envia, servidor valida |
| Collision Bounds | AABB (meia-largura padrão 10 px) | servidor (Fase 5, criaturas) |
| Render Position | double px de mundo, extrapolação + correção | cliente |
| Combat Position | ponto físico do conjurador | servidor (Fase 6) |

## Camadas
- `physicalposition.h`: aritmética inteira, conversões tile/mundo/tela, idêntico nos dois lados.
- `physicsbody`: simulação sem dependência do engine (`ICollisionWorld`).
- `PhysicsSystem` (servidor): liga corpos a `Creature`/`Game`; tick de 50 ms; consulta `isMovementBlocked()`.
- Protocolo: opcode `0xEA` (cliente->servidor) e `0x4E` (servidor->cliente), sub-tipo no 2º byte; handshake `HELLO`/`CONFIG` para manter clientes antigos no modo legado.
- Cliente: `InputSender` (<=20 pacotes/s), `RenderSmoother`, hooks em `Creature`/`MapView`.

## Compatibilidade
Com `freeMovement=false` (padrão) nada muda. Scripts legados enxergam apenas `Position`; `onStepIn/onStepOut` disparam quando o centro cruza o tile.

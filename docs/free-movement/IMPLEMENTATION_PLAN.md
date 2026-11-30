# IMPLEMENTATION_PLAN

| Fase | Entrega | Critério de aceite | Estado |
|---|---|---|---|
| 0 | Auditoria | relatório aprovado | CONCLUÍDA |
| 1 | Posição física: conversões, compatibilidade com `Position` real, precisão | testes passam (inclui UBSan/ASan); `freemoveprotocol.h` no cliente | CONCLUÍDA (ver PROGRESS.md) |
| 2 | Movimento no servidor: `PhysicsSystem` integrado a `Creature`/`Game`, config `freeMovement`, CMake | servidor compila; flag desligada = comportamento idêntico; testes de movimento | CONCLUÍDA (ver PROGRESS.md) |
| 3 | Protocolo: `supportsFreeMove`, `sendFreeMoveState`, `case 0xEA`, handshake | testes de pacote válido/truncado/flood; 2 clientes | pendente |
| 4 | Cliente: input contínuo, render físico, correção | teste manual 2 clientes; sem pacote por frame | pendente |
| 5 | AABB, broadphase, sliding, anti-stuck | testes de colisão | concluída (criaturas; itens seguem por tile) |
| 6 | Casting durante movimento, mira sub-tile | validações de combate preservadas | pendente |
| 7 | Geometria de combate (AoE circular, hitbox-aware) | testes de raio/borda | pendente |
| 8 | Debug (`/showgrid` etc.) | usa os mesmos dados da física | pendente |
| 9 | Pathfinding e integração | NPC/follow/teleport/respawn | pendente |
| 10 | Hardening e documentação final | latência, perda, exploits, benchmarks | pendente |

Regra: não avançar sem validar a anterior.

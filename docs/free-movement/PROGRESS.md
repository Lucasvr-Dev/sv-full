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
- Não executados: `freemove_netmessage_test` (precisa do engine), `walk_lua_test.lua` (sem luajit), compilação do TFS e do OTClient completos, Position REAL do cliente (`client/src/client/position.h` puxa o framework; testado só com stand-in de mesma assinatura).
- Reprovados: nenhum.

**Problemas conhecidos**
- `server/src/position.h` não é autossuficiente (precisa de `<ostream>`/`<cstdlib>` antes; o PCH cobre isso no build real).
- Em `toTile<>`, coordenadas negativas viram wrap em `uint16`; o chamador deve checar `isInsideMap()` (o `PhysicsBody` já trata fora do mapa como bloqueado).
- Posição inválida do cliente vira `z == 255`; checar `z <= 15`.
- Nada comitado: o ambiente só tem leitura do GitHub.

**Próxima etapa**: Fase 2 (integração do `PhysicsSystem` ao servidor).

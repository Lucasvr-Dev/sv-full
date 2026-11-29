# NETWORK_PROTOCOL

Fonte da especificação atual: `projeto-otserver/client/src/client/FREEMOVE_PROTOCOL.md` e `freemoveprotocol.h` (cópias idênticas em `server/src/` e `client/src/client/` desde a Fase 1).

Resumo: `0xEA` cliente->servidor (`HELLO` 3 B, `INPUT` 4 B); `0x4E` servidor->cliente (`CONFIG` 8 B, `STATE` 19 B). Little-endian; `STATE` = tile u16 x2, z u8, offset 1/8 px u8 x2, velocidade i16 px/s x2, flags, ackSeq.

Verificado na Fase 0: `0xEA` livre na entrada do servidor e do cliente; `0x4E` livre na saída do servidor e no cliente.

Estado: contrato definido e testado em isolamento (serialização); NÃO está ligado ao `ProtocolGame` de nenhum dos lados. Isso é a Fase 3.

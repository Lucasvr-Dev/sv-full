// Free Movement - Fase 3: adaptadores entre o contrato (freemoveprotocol.h, sem dependências)
// e o NetworkMessage do servidor. Header único usado pelo ProtocolGame E pelos testes, para que
// o que é testado seja exatamente o que roda no servidor.

#ifndef FS_FREEMOVENET_H
#define FS_FREEMOVENET_H

#include "networkmessage.h"
#include "freemoveprotocol.h"

struct FreeMoveWriter {
	NetworkMessage& msg;
	void u8(uint8_t v) { msg.addByte(v); }
	void u16(uint16_t v) { msg.add<uint16_t>(v); }
	void u32(uint32_t v) { msg.add<uint32_t>(v); }
	void i16(int16_t v) { msg.add<int16_t>(v); }
};

// ok() fica false depois de ler além do fim do pacote (NetworkMessage::isOverrun).
struct FreeMoveReader {
	NetworkMessage& msg;
	uint8_t u8() { return msg.getByte(); }
	uint16_t u16() { return msg.get<uint16_t>(); }
	uint32_t u32() { return msg.get<uint32_t>(); }
	int16_t i16() { return msg.get<int16_t>(); }
	bool ok() const { return !msg.isOverrun(); }
};

#endif // FS_FREEMOVENET_H

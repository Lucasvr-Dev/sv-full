// Free Movement - Fase 4: adaptadores entre o contrato (freemoveprotocol.h, sem dependências)
// e InputMessage/OutputMessage do OTClient. Espelha server/src/freemovenet.h.
#pragma once

#include "freemoveprotocol.h"
#include "framework/net/inputmessage.h"
#include "framework/net/outputmessage.h"

struct FreeMoveWriter
{
    OutputMessage& msg;
    void u8(const uint8_t v) { msg.addU8(v); }
    void u16(const uint16_t v) { msg.addU16(v); }
    void u32(const uint32_t v) { msg.addU32(v); }
    void i16(const int16_t v) { msg.addU16(static_cast<uint16_t>(v)); }
};

// InputMessage lança stdext::exception ao ler além do fim (tratado em ProtocolGame::parseMessage),
// então ok() é sempre verdadeiro quando a leitura termina.
struct FreeMoveReader
{
    InputMessage& msg;
    uint8_t u8() { return msg.getU8(); }
    uint16_t u16() { return msg.getU16(); }
    uint32_t u32() { return msg.getU32(); }
    int16_t i16() { return static_cast<int16_t>(msg.getU16()); }
    bool ok() const { return true; }
};

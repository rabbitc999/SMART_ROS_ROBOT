#ifndef __CMD_HEX_PARSER_HPP
#define __CMD_HEX_PARSER_HPP

#include "cmd_allocator.hpp"
#include "cmd_hex.h"

namespace Command
{
struct HexSink
{
    void *context;
    void (*packet)(void *, uint8_t, CmdHexDataPacket_T *);
    void (*crcError)(void *, uint8_t, uint8_t, uint32_t, uint32_t);
};

class HexParser
{
public:
    void init(Allocator memory, HexSink output, uint8_t port);
    void reset();
    bool feed(uint8_t byte, bool strict);
    bool active() const;
    bool awaitingHeader() const;
    static uint32_t crc32(const uint8_t *data, size_t bytes);

private:
    Allocator allocator;
    HexSink sink;
    uint8_t channel, state, header[4];
    uint8_t *body;
    uint16_t index, bodyLength;
    uint32_t receivedCrc;
};
}

#endif

#ifndef __CMD_STRING_PARSER_HPP
#define __CMD_STRING_PARSER_HPP

#include "cmd_allocator.hpp"
#include <stdint.h>

namespace Command
{
struct StringSink
{
    void *context;
    void (*line)(void *, uint8_t, char *, uint16_t);
    void (*overflow)(void *, uint8_t);
};

class StringParser
{
public:
    void init(Allocator memory, StringSink output, uint8_t port, uint16_t capacity);
    void reset();
    bool feed(uint8_t byte);
    bool active() const;

private:
    Allocator allocator;
    StringSink sink;
    char *buffer;
    uint16_t index, capacity;
    uint8_t channel;
    bool receiving, dropping, finalCarriage;
};
}

#endif

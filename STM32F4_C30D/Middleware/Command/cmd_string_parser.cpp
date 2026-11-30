#include "cmd_string_parser.hpp"

namespace Command
{
void StringParser::init(Allocator memory, StringSink output, uint8_t port, uint16_t bytes)
{
    allocator = memory;
    sink = output;
    channel = port;
    capacity = bytes;
    buffer = nullptr;
    index = 0;
    receiving = dropping = finalCarriage = false;
}

void StringParser::reset()
{
    if (buffer != nullptr) allocator.release(allocator.context, buffer);
    buffer = nullptr;
    index = 0;
    receiving = dropping = finalCarriage = false;
}

bool StringParser::active() const
{
    return receiving;
}

bool StringParser::feed(uint8_t byte)
{
    if (!receiving)
    {
        if (byte == '\r' || byte == '\n') return false;
        receiving = true;
        buffer = static_cast<char *>(allocator.allocate(allocator.context, capacity));
        dropping = buffer == nullptr || capacity < 2;
    }
    if (byte == '\n')
    {
        const bool complete = !dropping;
        if (complete)
        {
            if (!finalCarriage && index != 0 && buffer[index - 1] == '\r') --index;
            buffer[index] = '\0';
            if (sink.line != nullptr) sink.line(sink.context, channel, buffer, index);
        }
        reset();
        return complete;
    }
    if (!dropping)
    {
        if (index + 1 < capacity && byte != 0 && !finalCarriage)
            buffer[index++] = static_cast<char>(byte);
        else if (index + 1 == capacity && byte == '\r' && !finalCarriage)
            finalCarriage = true;
        else
        {
            /* Never execute a truncated line or the tail of an overflowing command. */
            dropping = true;
            if (sink.overflow != nullptr) sink.overflow(sink.context, channel);
        }
    }
    return false;
}
}

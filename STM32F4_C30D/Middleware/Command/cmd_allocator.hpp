#ifndef __CMD_ALLOCATOR_HPP
#define __CMD_ALLOCATOR_HPP

#include <stddef.h>

namespace Command
{
/* Caller-owned allocator; parsers never call malloc or global new. */
struct Allocator
{
    void *context;
    void *(*allocate)(void *context, size_t bytes);
    void (*release)(void *context, void *pointer);
};
}

#endif

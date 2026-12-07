#ifndef ATOM_CLI_DEBUG_OUTPUT_H
#define ATOM_CLI_DEBUG_OUTPUT_H

#include <stdbool.h>
#include <stddef.h>

enum
{
    DEBUG_OUTPUT_CAPACITY = 16 * 1024,
    DEBUG_OUTPUT_STREAMS = 2
};

typedef struct DebugOutput DebugOutput;

typedef struct
{
    size_t length, dropped;
    char bytes[DEBUG_OUTPUT_CAPACITY];
} DebugOutputBuffer;

DebugOutput *debug_output_open(void);
bool debug_output_pending(const DebugOutput *output);
void debug_output_take(DebugOutput *output, DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS]);
void debug_output_finish(DebugOutput *output, DebugOutputBuffer buffers[DEBUG_OUTPUT_STREAMS]);

#endif

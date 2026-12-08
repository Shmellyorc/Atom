#ifndef ATOM_CLI_DEBUG_INPUT_H
#define ATOM_CLI_DEBUG_INPUT_H

#include <stdbool.h>
#include <stdio.h>
#include <uv.h>
#include <yyjson.h>

typedef struct
{
    uv_loop_t loop;
    uv_pipe_t pipe;
    FILE *file;
    char chunk[4096], header[4096], *body;
    size_t offset, available, header_size, line_start, body_size, body_used;
    bool reading, closed;
} DebugInput;

bool debug_input_open(DebugInput *input);
yyjson_doc *debug_input_read(DebugInput *input, bool wait, const bool *expired);
void debug_input_close(DebugInput *input);

#endif

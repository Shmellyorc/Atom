#ifndef ATOM_DEBUG_WATCH_H
#define ATOM_DEBUG_WATCH_H

#include "vm/frame.h"

AtomValue debug_binding_value(const Frame *frame, DebugBinding binding);
AtomStatus debug_preview(AtomValue value, Buffer *out);
AtomStatus debug_watch(const Frame *frame, const char *text, Buffer *out, const char **error);

#endif

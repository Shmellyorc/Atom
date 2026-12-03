#ifndef ATOM_COROUTINE_H
#define ATOM_COROUTINE_H

#include "vm/frame.h"

#define ATOM_SUSPENDED ((AtomStatus)(ATOM_IO_ERROR + 1))
#define ATOM_CANCELLED ((AtomStatus)(ATOM_IO_ERROR + 2))
#define VALUE_CANCELLED ((AtomType)126)

AtomStatus coroutine_create(AtomVM *vm, AtomValue function, size_t argc, const AtomValue *args, AtomValue *out);
AtomStatus coroutine_resume(AtomVM *vm, AtomValue value, AtomValue *out);
AtomStatus coroutine_cancel(AtomVM *vm, AtomValue value, AtomValue *out);
AtomStatus coroutine_status(AtomVM *vm, AtomValue value, AtomValue *out);
AtomStatus coroutine_suspend(AtomVM *vm, Frame *frame, AtomValue value);

#endif

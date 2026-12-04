#ifndef ATOM_CLI_BUILD_H
#define ATOM_CLI_BUILD_H

#include "files.h"

#ifdef ATOM_CLI_NATIVE
#ifdef _WIN32
typedef void *CompilerProcess;
#else
#include <sys/types.h>
typedef pid_t CompilerProcess;
#endif

bool native_build(
    const AtomProgram *program, const AtomNativePackage *package, const char *output, bool strip, bool debug);
unsigned compiler_parallelism(void);
bool compiler_start(const char *compiler, char *const args[], CompilerProcess *child);
bool compiler_wait(const char *compiler, CompilerProcess child);
bool compiler_run(const char *compiler, char *const args[]);
#endif

#endif

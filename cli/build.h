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
bool compiler_prepare(void);
bool compiler_interrupted(void);
void compiler_finish(void);
bool compiler_commit(void);
unsigned compiler_parallelism(void);
bool compiler_start(const char *compiler, char *const args[], CompilerProcess *child);
bool compiler_wait(const char *compiler, CompilerProcess child);
/* On completion, sets finished to the slot even if that compiler failed. */
bool compiler_wait_next(const char *compiler,
                        const CompilerProcess *children,
                        unsigned count,
                        unsigned *finished);
bool compiler_run(const char *compiler, char *const args[]);
#endif

#endif

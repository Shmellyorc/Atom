#ifndef ATOM_CLI_BUILD_H
#define ATOM_CLI_BUILD_H

#include "files.h"

#ifdef ATOM_CLI_NATIVE
bool native_build(const AtomProgram *program, const AtomNativePackage *package, const char *output,
                  bool strip, bool debug);
bool compiler_run(const char *compiler, char *const args[]);
#endif

#endif

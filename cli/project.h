#ifndef ATOM_CLI_PROJECT_H
#define ATOM_CLI_PROJECT_H

#include "files.h"

bool project_load(const char *filename, AtomModulePaths *paths, size_t *explicit_paths);
void project_free(AtomModulePaths *paths, size_t explicit_paths);

#endif

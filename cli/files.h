#ifndef ATOM_CLI_FILES_H
#define ATOM_CLI_FILES_H

#include "atom_native.h"
#include <stdio.h>

bool file_write(void *context, const char *bytes, size_t length);
bool file_same_path(const char *left, const char *right);
char *file_executable_path(void);
FILE *file_open_read(const char *path);
FILE *file_temporary(const char *output, char **temporary);
bool file_finish(FILE *file, char *temporary, const char *output, bool ok);
bool file_replace(const char *temporary, const char *output);
void file_remove(const char *path);
bool bytecode_write(const AtomProgram *program, const char *output);

#endif

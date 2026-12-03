#ifndef ATOM_CLI_PUBLISH_H
#define ATOM_CLI_PUBLISH_H

#include "files.h"

#ifdef ATOM_CLI_PUBLISH
int bundle_read(char **bytes, size_t *length);
bool bundle_publish(const char *data, size_t size, const char *input, const char *output);
#endif

#endif

#ifndef ATOM_FILES_INTERNAL_H
#define ATOM_FILES_INTERNAL_H

#include "atom_native.h"

char *atom_module_candidate(const char *importer, const char *name);
bool atom_module_search(const AtomModulePaths *paths,
                        const char *importer,
                        const char *name,
                        AtomLoadModule load,
                        void *context,
                        AtomSource *source);

#endif

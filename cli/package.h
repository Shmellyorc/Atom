#ifndef ATOM_CLI_PACKAGE_H
#define ATOM_CLI_PACKAGE_H

#include "files.h"

typedef struct
{
    AtomModulePaths paths;
    const char *const *resources;
    size_t resource_count;
} PackageOptions;

bool package_create(AtomVM *vm,
                    const AtomProgram *entry,
                    const PackageOptions *options,
                    bool include_entry,
                    AtomNativePackage *out);
void package_dispose(AtomNativePackage *package);
bool package_emit_c(const AtomProgram *entry, const AtomNativePackage *package, const char *output);

#endif

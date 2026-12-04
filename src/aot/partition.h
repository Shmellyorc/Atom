#ifndef ATOM_AOT_PARTITION_H
#define ATOM_AOT_PARTITION_H

#include "atom_native.h"

enum
{
    AOT_MAX_PARTITIONS = 4
};

typedef struct
{
    unsigned count;
    uint8_t *modules;
} AotPartitions;

AotPartitions aot_partitions(const AtomProgram *program, const AtomNativePackage *package);
AtomStatus aot_emit_build_c(const AtomProgram *program,
                            const AtomNativePackage *package,
                            const AotPartitions *partitions,
                            AtomWrite write,
                            void *context);

#endif

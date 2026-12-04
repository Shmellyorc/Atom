#include "partition.h"
#include "bytecode/bytecode.h"

typedef struct
{
    size_t module, weight;
} ModuleWeight;

static size_t program_weight(const AtomProgram *program)
{
    size_t weight = 0;
    for (size_t i = 0; i < program->data->count; ++i)
    {
        weight += program->data->functions[i]->length;
    }
    return weight;
}

static int heavier_first(const void *a, const void *b)
{
    const ModuleWeight *left = a, *right = b;
    if (left->weight != right->weight)
    {
        return left->weight > right->weight ? -1 : 1;
    }
    return (left->module > right->module) - (left->module < right->module);
}

AotPartitions aot_partitions(const AtomProgram *program, const AtomNativePackage *package)
{
    // Compiler startup and object linking dominate small packages.
    const size_t minimum_instructions_per_partition = 1200;
    AotPartitions plan = { .count = 1 };
    if (package->module_count < 2 || package->module_count > SIZE_MAX / sizeof(ModuleWeight))
    {
        return plan;
    }
    size_t entry = program_weight(program), total = entry;
    for (size_t i = 0; i < package->module_count; ++i)
    {
        total += program_weight(package->modules[i]);
    }
    size_t count = total / minimum_instructions_per_partition;
    if (count > AOT_MAX_PARTITIONS)
    {
        count = AOT_MAX_PARTITIONS;
    }
    if (count > package->module_count + 1)
    {
        count = package->module_count + 1;
    }
    if (count < 2)
    {
        return plan;
    }
    ModuleWeight *weights = mem_atomic(package->module_count * sizeof(*weights));
    uint8_t *modules = mem_atomic(package->module_count);
    if (!weights || !modules)
    {
        mem_free(weights);
        mem_free(modules);
        return plan;
    }
    for (size_t i = 0; i < package->module_count; ++i)
    {
        weights[i] = (ModuleWeight){ .module = i, .weight = program_weight(package->modules[i]) };
    }
    qsort(weights, package->module_count, sizeof(*weights), heavier_first);
    size_t loads[AOT_MAX_PARTITIONS] = { entry };
    for (size_t i = 0; i < package->module_count; ++i)
    {
        size_t part = 0;
        for (size_t j = 1; j < count; ++j)
        {
            if (loads[j] < loads[part])
            {
                part = j;
            }
        }
        modules[weights[i].module] = (uint8_t)part;
        loads[part] += weights[i].weight;
    }
    mem_free(weights);
    return (AotPartitions){ .count = (unsigned)count, .modules = modules };
}

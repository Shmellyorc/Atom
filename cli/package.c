#include "package.h"
#include "build.h"
#include "common/name_index.h"
#include <stdlib.h>
#include <string.h>

typedef struct
{
    char *data;
    size_t size, capacity;
} Bytes;

typedef struct Module Module;
struct Module
{
    Module *next;
    AtomSource source;
    AtomProgram *program;
};

typedef struct
{
    const PackageOptions *options;
    Module *first, *last;
    NameIndex sources;
    Bytes body;
} PackageWriter;

static bool append(void *context, const char *data, size_t length)
{
    Bytes *bytes = context;
    if (length > SIZE_MAX - bytes->size)
    {
        return false;
    }
    size_t needed = bytes->size + length;
    if (needed > bytes->capacity)
    {
        size_t capacity = bytes->capacity ? bytes->capacity : 4096;
        while (capacity < needed)
        {
            capacity = capacity <= SIZE_MAX / 2 ? capacity * 2 : needed;
        }
        char *next = realloc(bytes->data, capacity);
        if (!next)
        {
            return false;
        }
        bytes->data = next;
        bytes->capacity = capacity;
    }
    if (length)
    {
        memcpy(bytes->data + bytes->size, data, length);
    }
    bytes->size = needed;
    return true;
}

static bool field(Bytes *bytes, const char *data, size_t length)
{
    uint64_t size = length;
    unsigned char count[8];
    for (unsigned i = 0; i < 8; ++i)
    {
        count[i] = (unsigned char)(size >> (i * 8));
    }
    return append(bytes, (const char *)count, sizeof(count)) && append(bytes, data, length);
}

static bool
record(Bytes *bytes, char type, const char *parent, const char *name, const char *data, size_t length)
{
    return append(bytes, &type, 1) && (!parent || field(bytes, parent, strlen(parent) + 1)) &&
           field(bytes, name, strlen(name) + 1) && field(bytes, data, length);
}

static bool visit(void *context, const char *importer, const char *name)
{
    PackageWriter *package = context;
    AtomSource source;
    if (!atom_path_module_load((void *)&package->options->paths, importer, name, &source))
    {
        fprintf(stderr, "%s: cannot package module '%s'\n", importer, name);
        return false;
    }
    bool ok =
        record(&package->body, ATOM_PACKAGE_EDGE, importer, name, source.filename, strlen(source.filename) + 1);
    if (ok && !name_index_find(&package->sources, 0, NULL, source.filename))
    {
        Module *module = malloc(sizeof(*module));
        if (module && name_index_add(&package->sources, 0, NULL, source.filename, module))
        {
            *module = (Module){ .source = source };
            if (package->last)
            {
                package->last->next = module;
            }
            else
            {
                package->first = module;
            }
            package->last = module;
            return record(
                &package->body, ATOM_PACKAGE_MODULE, NULL, source.filename, source.source, source.length);
        }
        free(module);
        ok = false;
    }
    atom_file_module_release(NULL, &source);
    return ok;
}

static bool resources(PackageWriter *package)
{
    for (size_t i = 0; i < package->options->resource_count; ++i)
    {
        const char *argument = package->options->resources[i];
        const char *eq = strchr(argument, '=');
        if (!eq || eq == argument || !eq[1])
        {
            fputs("error: resource must use NAME=FILE\n", stderr);
            return false;
        }
        size_t length = (size_t)(eq - argument);
        for (size_t j = 0; j < i; ++j)
        {
            if (!strncmp(argument, package->options->resources[j], length) &&
                package->options->resources[j][length] == '=')
            {
                fputs("error: duplicate resource name\n", stderr);
                return false;
            }
        }
        char *name = malloc(length + 1), *data = NULL;
        if (!name)
        {
            return false;
        }
        memcpy(name, argument, length);
        name[length] = 0;
        size_t size;
        bool ok = atom_file_read(eq + 1, &data, &size);
        if (!ok)
        {
            fprintf(stderr, "%s: cannot read resource\n", eq + 1);
        }
        if (ok)
        {
            ok = record(&package->body, ATOM_PACKAGE_RESOURCE, NULL, name, data, size);
        }
        free(name);
        free(data);
        if (!ok)
        {
            return false;
        }
    }
    return true;
}

bool package_create(AtomVM *vm,
                    const AtomProgram *entry,
                    const PackageOptions *options,
                    bool include_entry,
                    AtomNativePackage *out)
{
    *out = (AtomNativePackage){ 0 };
    Bytes encoded = { 0 };
    bool ok = !include_entry || atom_encode(entry, append, &encoded) == ATOM_OK;
    PackageWriter package = { .options = options };
    if (ok)
    {
        ok = append(&package.body, ATOM_PACKAGE_MAGIC, 8) && field(&package.body, encoded.data, encoded.size);
    }
    free(encoded.data);
    if (ok)
    {
        ok = atom_visit_file_imports(entry, visit, &package);
    }
    size_t count = 0;
    for (Module *module = package.first; ok && module; module = module->next)
    {
        AtomStatus status = atom_compile(vm, &module->source, &module->program);
        ok = status == ATOM_OK && atom_visit_file_imports(module->program, visit, &package);
        ++count;
    }
    if (ok)
    {
        ok = resources(&package);
    }
    AtomProgram **modules = NULL;
    if (ok && !include_entry && count)
    {
        modules = calloc(count, sizeof(*modules));
        ok = modules != NULL;
    }
    size_t index = 0;
    name_index_free(&package.sources);
    while (package.first)
    {
        Module *module = package.first;
        package.first = module->next;
        atom_file_module_release(NULL, &module->source);
        if (modules)
        {
            modules[index++] = module->program;
        }
        else
        {
            atom_program_free(module->program);
        }
        free(module);
    }
    if (ok)
    {
        *out = (AtomNativePackage){
            .data = package.body.data, .size = package.body.size, .modules = modules, .module_count = index
        };
    }
    else
    {
        free(package.body.data);
    }
    return ok;
}

void package_dispose(AtomNativePackage *package)
{
    for (size_t i = 0; i < package->module_count; ++i)
    {
        atom_program_free(package->modules[i]);
    }
    free((void *)package->modules);
    free((void *)package->data);
}

bool package_emit_c(const AtomProgram *entry, const AtomNativePackage *package, const char *output)
{
    char *temporary;
    FILE *file = file_temporary(output, &temporary);
    if (!file)
    {
        return false;
    }
    bool ok = atom_emit_packaged_c(entry, package, file_write, file) == ATOM_OK;
    return file_finish(file, temporary, output, ok);
}

#include "atom_native.h"
#include "name_index.h"
#include <string.h>

typedef struct
{
    const unsigned char *p, *end;
} Reader;

typedef struct
{
    unsigned kind;
    const char *from, *name;
    const unsigned char *data;
    size_t size;
} Record;

typedef struct
{
    NameIndex records;
    AtomPackage package;
} PackageIndex;

static const unsigned char *field(Reader *input, size_t *length)
{
    if ((size_t)(input->end - input->p) < 8)
    {
        return NULL;
    }
    uint64_t size = 0;
    for (unsigned i = 0; i < 8; ++i)
    {
        size |= (uint64_t)*input->p++ << (i * 8);
    }
    if (size > (size_t)(input->end - input->p))
    {
        return NULL;
    }
    const unsigned char *bytes = input->p;
    *length = (size_t)size;
    input->p += *length;
    return bytes;
}

static bool terminated(const unsigned char *data, size_t size)
{
    return data && size && !data[size - 1] && !memchr(data, 0, size - 1);
}

static const char *string(Reader *input)
{
    size_t size = 0;
    const unsigned char *data = field(input, &size);
    return terminated(data, size) ? (const char *)data : NULL;
}

static bool record(Reader *input, Record *out)
{
    out->kind = *input->p++;
    out->from = out->kind == ATOM_PACKAGE_EDGE ? string(input) : NULL;
    if (out->kind == ATOM_PACKAGE_EDGE && !out->from)
    {
        return false;
    }
    if (out->kind < ATOM_PACKAGE_EDGE || out->kind > ATOM_PACKAGE_RESOURCE)
    {
        return false;
    }
    out->name = string(input);
    if (!out->name || !*out->name)
    {
        return false;
    }
    out->data = field(input, &out->size);
    return out->data && (out->kind != ATOM_PACKAGE_EDGE || terminated(out->data, out->size));
}

bool atom_package_open(AtomPackage *package, const void *data, size_t size)
{
    if (!package || !data || size < 16 || size > PTRDIFF_MAX || memcmp(data, ATOM_PACKAGE_MAGIC, 8))
    {
        return false;
    }
    const unsigned char *bytes = data;
    Reader input = { bytes + 8, bytes + size };
    size_t entry_length = 0;
    const unsigned char *entry = field(&input, &entry_length);
    if (!entry)
    {
        return false;
    }
    *package = (AtomPackage){ entry, entry_length, input.p, input.end };
    Record item;
    while (input.p < input.end)
    {
        if (!record(&input, &item))
        {
            return false;
        }
    }
    return true;
}

static bool find(AtomPackage *package, unsigned kind, const char *from, const char *name, Record *out)
{
    Reader input = { package->records, package->end };
    while (input.p < input.end)
    {
        if (!record(&input, out))
        {
            return false;
        }
        if (out->kind == kind && !strcmp(out->name, name) && (!from || !strcmp(from, out->from)))
        {
            return true;
        }
    }
    return false;
}

static bool load_module(void *context, const char *importer, const char *name, AtomSource *out)
{
    AtomPackage *package = context;
    Record edge, source;
    if (!find(package, ATOM_PACKAGE_EDGE, importer, name, &edge) ||
        !find(package, ATOM_PACKAGE_MODULE, NULL, (const char *)edge.data, &source))
    {
        return false;
    }
    *out = (AtomSource){ source.name, (const char *)source.data, source.size };
    return true;
}

static bool load_resource(void *context, const char *name, const void **bytes, size_t *length)
{
    Record item;
    if (!find(context, ATOM_PACKAGE_RESOURCE, NULL, name, &item))
    {
        return false;
    }
    *bytes = item.data;
    *length = item.size;
    return true;
}

static bool
indexed_record(const PackageIndex *index, unsigned kind, const char *from, const char *name, Record *out)
{
    const unsigned char *position = name_index_find(&index->records, kind, from, name);
    if (!position)
    {
        return false;
    }
    Reader input = { position, index->package.end };
    return record(&input, out);
}

static bool indexed_module(void *context, const char *importer, const char *name, AtomSource *out)
{
    PackageIndex *index = context;
    Record edge, source;
    if (!importer)
    {
        return load_module(&index->package, importer, name, out);
    }
    if (!indexed_record(index, ATOM_PACKAGE_EDGE, importer, name, &edge) ||
        !indexed_record(index, ATOM_PACKAGE_MODULE, NULL, (const char *)edge.data, &source))
    {
        return false;
    }
    *out = (AtomSource){ source.name, (const char *)source.data, source.size };
    return true;
}

static bool indexed_resource(void *context, const char *name, const void **bytes, size_t *length)
{
    Record item;
    if (!indexed_record(context, ATOM_PACKAGE_RESOURCE, NULL, name, &item))
    {
        return false;
    }
    *bytes = item.data;
    *length = item.size;
    return true;
}

static PackageIndex *package_index(const AtomPackage *package)
{
    Reader input = { package->records, package->end };
    Record item;
    // Small packages can use the validated record stream directly.
    for (unsigned i = 0; i < 32; ++i)
    {
        if (input.p == input.end || !record(&input, &item))
        {
            return NULL;
        }
    }
    PackageIndex *index = mem_alloc(sizeof(*index));
    if (!index)
    {
        return NULL;
    }
    index->package = *package;
    input.p = package->records;
    while (input.p < input.end)
    {
        const unsigned char *position = input.p;
        if (!record(&input, &item) ||
            !name_index_add(&index->records, item.kind, item.from, item.name, position))
        {
            name_index_free(&index->records);
            mem_free(index);
            return NULL;
        }
    }
    return index;
}

void atom_package_config(AtomPackage *package, AtomConfig *config)
{
    config->load_module = load_module;
    config->release_module = NULL;
    config->module_context = package;
    config->load_resource = load_resource;
    config->resource_context = package;
}

void package_index_config(AtomConfig *config)
{
    if (config->load_module != load_module || config->load_resource != load_resource ||
        config->module_context != config->resource_context || !config->module_context)
    {
        return;
    }
    PackageIndex *index = package_index(config->module_context);
    if (index)
    {
        config->load_module = indexed_module;
        config->load_resource = indexed_resource;
        config->module_context = index;
        config->resource_context = index;
    }
}

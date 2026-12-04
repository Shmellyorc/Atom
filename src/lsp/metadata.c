#include "lsp.h"

#define ALWAYS true
#ifdef ATOM_WITH_UV
#define UV true
#else
#define UV false
#endif
#ifdef ATOM_WITH_REGEX
#define REGEX true
#else
#define REGEX false
#endif
#ifdef ATOM_WITH_TLS
#define TLS true
#else
#define TLS false
#endif
#define API(module, name, parameters, result, docs, feature) {module, name, parameters, result, docs, feature},
static const Metadata entries[] = {
#include "stdlib.def"
};
#undef API

const Metadata *metadata_all(size_t *count)
{
    *count = sizeof(entries) / sizeof(*entries);
    return entries;
}

const Metadata *metadata(const char *module, const char *name)
{
    if (!module || !name)
    {
        return NULL;
    }
    for (size_t i = 0; i < sizeof(entries) / sizeof(*entries); ++i)
    {
        if (!strcmp(entries[i].module, module) && !strcmp(entries[i].name, name))
        {
            return &entries[i];
        }
    }
    return NULL;
}

bool module_known(const char *module)
{
    if (module && *module)
    {
        for (size_t i = 0; i < sizeof(entries) / sizeof(*entries); ++i)
        {
            if (!strcmp(entries[i].module, module))
            {
                return true;
            }
        }
    }
    return false;
}

bool module_available(const char *module)
{
    if (!module)
    {
        return false;
    }
    if (!*module)
    {
        return true;
    }
#define ATOM_MODULE(name, permission) if (!strcmp(module, #name)) return true;
#include "stdlib/catalog.h"
#undef ATOM_MODULE
    return false;
}

bool metadata_available(const Metadata *entry)
{
    return entry && entry->enabled && module_available(entry->module);
}

bool descriptor(const char *name)
{
    if (!name)
    {
        return false;
    }
    for (unsigned i = 0; i < D_COUNT; ++i)
    {
        if (i != D_TYPE && i != D_NULL && !strcmp(name, descriptor_names[i]))
        {
            return true;
        }
    }
    return false;
}

const char *keyword_doc(TokenKind kind)
{
    switch (kind)
    {
    case T_NULL:
        return "The absence of a value.";
    case T_TRUE:
    case T_FALSE:
        return "A Boolean literal.";
    case T_CONST:
        return "Declares a binding that cannot be reassigned.";
    case T_FUNC:
        return "Defines a named or anonymous function with an indented body.";
    case T_IF:
    case T_ELIF:
    case T_ELSE:
        return "Chooses a branch using truthiness.";
    case T_WHILE:
        return "Repeats the body while the condition is truthy.";
    case T_FOR:
    case T_IN:
        return "Iterates values or key/value pairs.";
    case T_BREAK:
        return "Leaves the current loop.";
    case T_CONTINUE:
        return "Continues with the next loop iteration.";
    case T_RETURN:
        return "Returns a value or null from the function or source entry point.";
    case T_PASS:
        return "Provides an empty statement in a block.";
    case T_USE:
    case T_AS:
        return "Imports a built-in module or a quoted file path with an alias.";
    case T_EXPORT:
        return "Exposes a module-level binding to importers.";
    case T_TRY:
    case T_CATCH:
    case T_FINALLY:
        return "Handles raised values and runs cleanup.";
    case T_THROW:
        return "Raises a value.";
    case T_YIELD:
        return "Suspends a coroutine and yields a value.";
    case T_AND:
    case T_OR:
        return "Short-circuits and returns the selected operand.";
    case T_NOT:
        return "Negates the operand's truthiness.";
    default:
        return NULL;
    }
}

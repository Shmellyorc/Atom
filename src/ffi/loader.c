#include "ffi_internal.h"

#ifdef _WIN32
#include "common/win_encoding.h"

static AtomStatus loader_error(AtomVM *vm, const char *operation)
{
    unsigned long code = GetLastError();
    return vm ? vm_fail(
                    vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "%s (Windows error %lu)", operation, code)
              : ATOM_RUNTIME_ERROR;
}

AtomStatus ffi_open_library(AtomVM *vm, const char *path, void **out)
{
    wchar_t *wide = win_wide(path);
    if (!wide)
    {
        return atom_error(vm, "cannot convert native library path");
    }
    *out = LoadLibraryW(wide);
    AtomStatus status = *out ? ATOM_OK : loader_error(vm, "could not load native library");
    free(wide);
    return status;
}

AtomStatus ffi_find_symbol(AtomVM *vm, void *handle, const char *name, void **out)
{
    FARPROC symbol = GetProcAddress((HMODULE)handle, name);
    if (!symbol)
    {
        return loader_error(vm, "could not find native symbol");
    }
    _Static_assert(sizeof(symbol) == sizeof(*out), "incompatible native symbol representation");
    memcpy(out, &symbol, sizeof(symbol));
    return ATOM_OK;
}

AtomStatus ffi_close_library(AtomVM *vm, void *handle)
{
    return FreeLibrary((HMODULE)handle) ? ATOM_OK : loader_error(vm, "could not close native library");
}
#else
#include <dlfcn.h>

AtomStatus ffi_open_library(AtomVM *vm, const char *path, void **out)
{
    *out = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    return *out ? ATOM_OK : atom_error(vm, dlerror());
}

AtomStatus ffi_find_symbol(AtomVM *vm, void *handle, const char *name, void **out)
{
    dlerror();
    void *symbol = dlsym(handle, name);
    const char *error = dlerror();
    if (error || !symbol)
    {
        return atom_error(vm, error ? error : "native symbol has no address");
    }
    *out = symbol;
    return ATOM_OK;
}

AtomStatus ffi_close_library(AtomVM *vm, void *handle)
{
    if (!dlclose(handle))
    {
        return ATOM_OK;
    }
    return vm ? atom_error(vm, dlerror()) : ATOM_RUNTIME_ERROR;
}
#endif

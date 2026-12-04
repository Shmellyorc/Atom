#include "build.h"
#include "aot/partition.h"
#include "common/common.h"
#include "native_paths.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include "common/win_encoding.h"
#else
#include <signal.h>
#include <unistd.h>
#endif

static char *join(const char *root, const char *path)
{
    size_t a = strlen(root), b = strlen(path);
    if (b >= SIZE_MAX - a - 1)
    {
        return NULL;
    }
    char *name = malloc(a + b + 2);
    if (!name)
    {
        return NULL;
    }
    memcpy(name, root, a);
    name[a] = '/';
    memcpy(name + a + 1, path, b + 1);
    return name;
}

static char *installation(void)
{
    char *path = file_executable_path();
    if (!path)
    {
        return NULL;
    }
    char *slash = strrchr(path, '/');
#ifdef _WIN32
    char *backslash = strrchr(path, '\\');
    if (backslash && (!slash || backslash > slash))
    {
        slash = backslash;
    }
#endif
    if (!slash)
    {
        free(path);
        return NULL;
    }
    *slash = 0;
    char *root = join(path, atom_install_root);
    free(path);
    return root;
}

static bool available(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = win_wide(path);
    bool exists = wide && GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
    free(wide);
    return exists;
#else
    return access(path, R_OK) == 0;
#endif
}

static bool compile_objects(char *compiler,
                            char *source,
                            const char *include,
                            const char *output,
                            bool debug,
                            unsigned parts,
                            char **objects)
{
    unsigned jobs = compiler_parallelism();
    CompilerProcess children[AOT_MAX_PARTITIONS];
    unsigned running = 0;
    unsigned i = 0;
    bool ok = true;
    while (ok && (i < parts || running))
    {
        while (i < parts && running < jobs && ok)
        {
            FILE *object = file_temporary(output, &objects[i]);
            if (!object || fclose(object))
            {
                ok = false;
                break;
            }
            char define[32];
            snprintf(define, sizeof(define), "-DATOM_NATIVE_PART=%u", i);
            char *args[] = { compiler, "-O2",  "-std=c17", "-I",       (char *)include,     define, "-x", "c",
                             "-c",     source, "-o",       objects[i], debug ? "-g" : NULL, NULL };
            ok = compiler_start(compiler, args, &children[running]);
            if (ok)
            {
                ++running;
                ++i;
            }
        }
        if (ok)
        {
            unsigned finished = running;
            ok = compiler_wait_next(compiler, children, running, &finished);
            if (finished < running)
            {
                children[finished] = children[--running];
            }
        }
    }
    // Wait for the remaining workers before removing any of their files.
    for (unsigned j = 0; j < running; ++j)
    {
        compiler_wait(compiler, children[j]);
    }
    return ok;
}

bool native_build(
    const AtomProgram *program, const AtomNativePackage *package, const char *output, bool strip, bool debug)
{
#ifndef _WIN32
    // An inherited SIGCHLD ignore disposition can make the kernel reap our compilers.
    struct sigaction children = { .sa_handler = SIG_DFL };
    sigemptyset(&children.sa_mask);
    if (sigaction(SIGCHLD, &children, NULL) != 0)
    {
        return false;
    }
#endif
    char *source, *executable = NULL;
    FILE *file = file_temporary(output, &source);
    if (!file)
    {
        return false;
    }
    AtomNativePackage selected = package ? *package : (AtomNativePackage){ 0 };
    selected.prune_modules = selected.size != 0;
    AotPartitions partitions = aot_partitions(program, &selected);
    unsigned parts = partitions.count;
    bool ok = aot_emit_build_c(program, &selected, &partitions, file_write, file) == ATOM_OK;
    mem_free(partitions.modules);
    if (fclose(file))
    {
        ok = false;
    }
    FILE *destination = ok ? file_temporary(output, &executable) : NULL;
    if (destination && fclose(destination))
    {
        ok = false;
    }
    char *prefix = executable ? installation() : NULL;
    char *header = prefix ? join(prefix, atom_install_include) : NULL;
    char *archive = prefix ? join(prefix, atom_install_archives[0]) : NULL;
    bool installed = header && archive && available(header) && available(archive);
    const char *include = installed ? header : atom_build_include;
    free(archive);

    enum
    {
        COUNT = sizeof(atom_build_archives) / sizeof(*atom_build_archives),
        SYSTEM_COUNT = sizeof(atom_native_system) / sizeof(*atom_native_system)
    };
    char *resolved[COUNT] = { 0 };
    char *objects[AOT_MAX_PARTITIONS] = { 0 };
    char *args[COUNT + SYSTEM_COUNT + AOT_MAX_PARTITIONS + 20];
    size_t argc = 0;
    char *compiler = getenv("ATOM_CC");
    if (!compiler || !*compiler)
    {
#ifdef _WIN32
        compiler = "gcc";
#else
        compiler = "cc";
#endif
    }
    args[argc++] = compiler;
    args[argc++] = "-O2";
#ifdef __APPLE__
    args[argc++] = "-Wl,-dead_strip";
#else
    args[argc++] = "-Wl,--gc-sections";
#endif
#ifdef _WIN32
    args[argc++] = "-static";
#endif
    if (strip)
    {
        args[argc++] = "-s";
    }
    if (debug)
    {
        args[argc++] = "-g";
    }
    ok = ok && executable != NULL;
    if (parts > 1)
    {
        ok = ok && compile_objects(compiler, source, include, output, debug, parts, objects);
        for (unsigned i = 0; i < parts && ok; ++i)
        {
            args[argc++] = objects[i];
        }
    }
    else
    {
        args[argc++] = "-std=c17";
        args[argc++] = "-I";
        args[argc++] = (char *)include;
        args[argc++] = "-x";
        args[argc++] = "c";
        args[argc++] = source;
        args[argc++] = "-x";
        args[argc++] = "none";
    }
    for (size_t i = 0; i < COUNT && ok; ++i)
    {
        if (installed)
        {
            resolved[i] = join(prefix, atom_install_archives[i]);
        }
        if (installed && !resolved[i])
        {
            ok = false;
        }
        if (ok)
        {
            char *path = installed ? resolved[i] : (char *)atom_build_archives[i];
            if (!selected.prune_modules || i < atom_required_archives || available(path))
            {
                args[argc++] = path;
            }
        }
    }
    for (size_t i = 0; i + 1 < SYSTEM_COUNT; ++i)
    {
        args[argc++] = (char *)atom_native_system[i];
    }
    args[argc++] = "-o";
    args[argc++] = executable;
    args[argc] = NULL;

    if (ok)
    {
        ok = compiler_run(compiler, args);
    }
#ifndef _WIN32
    if (ok)
    {
        ok = chmod(executable, 0755) == 0;
    }
#endif
    if (ok)
    {
        ok = file_replace(executable, output);
    }
    if (!ok && executable)
    {
        file_remove(executable);
    }
    file_remove(source);
    for (unsigned i = 0; i < parts; ++i)
    {
        if (objects[i])
        {
            file_remove(objects[i]);
            free(objects[i]);
        }
    }
    for (size_t i = 0; i < COUNT; ++i)
    {
        free(resolved[i]);
    }
    free(executable);
    free(source);
    free(header);
    free(prefix);
    return ok;
}

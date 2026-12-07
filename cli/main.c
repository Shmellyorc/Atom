#include "files.h"
#include "diagnostic.h"
#include "publish.h"
#include "build.h"
#include "package.h"
#include "project.h"
#include "repl.h"
#ifdef ATOM_CLI_DEBUG
int atom_debug(void);
#endif
#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

typedef enum
{
    RUN,
    COMPILE,
    CHECK,
    DISASSEMBLE,
    PUBLISH,
    BUILD,
    EMIT_C,
    FORMAT
} Command;

static void usage(FILE *out)
{
    fputs("Usage: atom run FILE [--vm"
#ifdef ATOM_WITH_JIT
          "|--jit"
#endif
          "] [--profile] [--project FILE] [--module-path DIRECTORY] [-- ARG ...]\n"
          "       atom compile FILE [-o FILE]\n"
#ifdef ATOM_CLI_PUBLISH
          "       atom publish FILE -o EXECUTABLE [--project FILE] [--module-path DIRECTORY] [--resource "
          "NAME=FILE]\n"
#endif
#ifdef ATOM_CLI_NATIVE
          "       atom build FILE -o EXECUTABLE [--strip|--debug] [--project FILE] [--module-path DIRECTORY] "
          "[--resource NAME=FILE]\n"
#endif
          "       atom emit-c FILE -o FILE [--project FILE] [--module-path DIRECTORY] [--resource NAME=FILE]\n"
          "       atom check FILE\n"
#ifdef ATOM_CLI_DEBUG
          "       atom debug --stdio\n"
#endif
          "       atom fmt FILE\n"
          "       atom repl\n"
          "       atom disassemble FILE\n"
          "       atom version\n"
          "       atom help\n"
          "       atomc FILE [-o FILE]\n",
          out);
}

static bool ends_with(const char *name, const char *suffix)
{
    size_t length = strlen(name), end = strlen(suffix);
    return length >= end && !strcmp(name + length - end, suffix);
}

static void diagnostic(const AtomVM *vm, const char *path, const char *source, size_t length)
{
    const AtomDiagnostic *d = atom_diagnostic(vm);
    Buffer summary = { 0 };
    if (cli_diagnostic_summary(&summary, d))
    {
        fprintf(stderr, "%s\n", summary.data);
    }
    else
    {
        fprintf(stderr, "error: %s\n", d->message ? d->message : "operation failed");
    }
    mem_free(summary.data);
    if (d->line && source && d->filename && !strcmp(path, d->filename))
    {
        size_t offset = 0;
        for (uint32_t line = 1; line < d->line && offset < length; ++line)
        {
            while (offset < length && source[offset] != '\n')
            {
                ++offset;
            }
            if (offset < length)
            {
                ++offset;
            }
        }
        size_t end = offset;
        while (end < length && source[end] != '\n' && source[end] != '\r')
        {
            ++end;
        }
        if (end > offset)
        {
            fputs("  ", stderr);
            fwrite(source + offset, 1, end - offset, stderr);
            fputs("\n  ", stderr);
            uint32_t col = 1;
            for (size_t i = offset; i < end && col < d->column; ++i)
            {
                unsigned char ch = (unsigned char)source[i];
                if ((ch & 0xc0) != 0x80)
                {
                    fputc(ch == '\t' ? '\t' : ' ', stderr);
                    ++col;
                }
            }
            fputs("^\n", stderr);
        }
    }
    if (d->trace)
    {
        fputs(d->trace, stderr);
    }
}

static char *default_output(const char *input)
{
    size_t length = strlen(input);
    if (ends_with(input, ".atom"))
    {
        length -= 5;
    }
    if (length > SIZE_MAX - sizeof(".atomb"))
    {
        return NULL;
    }
    char *output = malloc(length + sizeof(".atomb"));
    if (!output)
    {
        return NULL;
    }
    memcpy(output, input, length);
    memcpy(output + length, ".atomb", sizeof(".atomb"));
    return output;
}

static bool compile_output(const AtomProgram *program, const char *input, const char *output)
{
    char *path = atom_file_canonical(output);
    bool same = path && file_same_path(input, path);
    free(path);
    if (same)
    {
        fputs("error: output would overwrite the input\n", stderr);
        return false;
    }
    if (bytecode_write(program, output))
    {
        return true;
    }
    fprintf(stderr, "%s: cannot write bytecode\n", output);
    return false;
}

static AtomVM *new_vm(bool jit, int argc, char **argv, AtomModulePaths *paths, AtomPackage *package)
{
    AtomConfig config = { .write = file_write,
                          .write_context = stdout,
                          .load_module = atom_path_module_load,
                          .release_module = atom_file_module_release,
                          .module_context = paths,
                          .share_loaders_with_workers = true,
                          .allow_ffi = true,
                          .allow_files = true,
                          .jit = jit,
                          .allow_process = true,
                          .allow_network = true,
                          .argc = (size_t)argc,
                          .argv = (const char *const *)argv };
    if (package)
    {
        atom_package_config(package, &config);
    }
    return atom_vm_new(&config);
}

#ifdef ATOM_CLI_PUBLISH
static int run_bundle(char *bytes, size_t length, int argc, char **argv)
{
    AtomPackage package;
    if (!atom_package_open(&package, bytes, length) || !package.entry_length)
    {
        free(bytes);
        fputs("error: invalid application package\n", stderr);
        return 1;
    }
    AtomVM *vm = new_vm(false, argc, argv, NULL, &package);
    if (!vm)
    {
        free(bytes);
        return 1;
    }
    AtomProgram *program = NULL;
    AtomStatus status = atom_decode(vm, package.entry, package.entry_length, &program);
    if (status == ATOM_OK)
    {
        status = atom_run(vm, program, NULL);
    }
    if (status != ATOM_OK)
    {
        diagnostic(vm, NULL, NULL, 0);
    }
    atom_program_free(program);
    atom_vm_free(vm);
    free(bytes);
    return status == ATOM_OK ? 0 : 1;
}
#endif

#ifdef ATOM_CLI_NATIVE
static int native_build_exit(int status)
{
    compiler_finish();
    if (compiler_interrupted())
    {
        fputs("error: native build interrupted\n", stderr);
        return 130;
    }
    return status;
}
#endif

static int atom_main(int argc, char **argv)
{
#ifdef ATOM_CLI_PUBLISH
    char *embedded;
    size_t embedded_size;
    int bundled = bundle_read(&embedded, &embedded_size);
    if (bundled > 0)
    {
        return run_bundle(embedded, embedded_size, argc - 1, argv + 1);
    }
    if (bundled < 0)
    {
        fputs("error: invalid embedded bytecode\n", stderr);
        return 1;
    }
#endif
    if (argc == 2 && (!strcmp(argv[1], "version") || !strcmp(argv[1], "--version")))
    {
        puts("Atom " ATOM_VERSION);
        return 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "help") || !strcmp(argv[1], "--help")))
    {
        usage(stdout);
        return 0;
    }
#ifdef ATOM_CLI_DEBUG
    if (argc == 3 && !strcmp(argv[1], "debug") && !strcmp(argv[2], "--stdio"))
    {
        return atom_debug();
    }
#endif
    if (argc == 2 && !strcmp(argv[1], "repl"))
    {
        AtomVM *vm = new_vm(false, 0, NULL, NULL, NULL);
        if (!vm)
        {
            fputs("error: cannot initialize Atom\n", stderr);
            return 1;
        }
        int status = repl_run(vm);
        atom_vm_free(vm);
        return status;
    }
    if (argc < 2)
    {
        usage(stderr);
        return 2;
    }
    int index = 2;
    Command command;
    if (!strcmp(argv[1], "compile"))
    {
        command = COMPILE;
    }
#ifdef ATOM_CLI_PUBLISH
    else if (!strcmp(argv[1], "publish"))
    {
        command = PUBLISH;
    }
#endif
#ifdef ATOM_CLI_NATIVE
    else if (!strcmp(argv[1], "build"))
    {
        command = BUILD;
    }
#endif
    else if (!strcmp(argv[1], "emit-c"))
    {
        command = EMIT_C;
    }
    else if (!strcmp(argv[1], "fmt"))
    {
        command = FORMAT;
    }
    else if (!strcmp(argv[1], "check"))
    {
        command = CHECK;
    }
    else if (!strcmp(argv[1], "disassemble"))
    {
        command = DISASSEMBLE;
    }
    else if (!strcmp(argv[1], "run"))
    {
        command = RUN;
    }
    else if (ends_with(argv[0], "atomc") || ends_with(argv[0], "atomc.exe"))
    {
        command = COMPILE;
        index = 1;
    }
    else
    {
        usage(stderr);
        return 2;
    }
    if (index >= argc)
    {
        usage(stderr);
        return 2;
    }
    const char *input = argv[index++], *output = NULL, *project = NULL;
    bool packaged_output = command == PUBLISH || command == BUILD || command == EMIT_C;
    const char **options = calloc((size_t)argc, 2 * sizeof(*options));
    if (!options)
    {
        return 1;
    }
    PackageOptions package = { .paths.directories = options, .resources = options + argc };
    bool jit = false, profiling = false;
#ifdef ATOM_CLI_NATIVE
    bool strip = false, debug = false;
#endif
    while (index < argc)
    {
        if (command == RUN && !strcmp(argv[index], "--"))
        {
            ++index;
            break;
        }
        if (command == RUN && !strcmp(argv[index], "--vm"))
        {
            jit = false;
            ++index;
        }
#ifdef ATOM_WITH_JIT
        else if (command == RUN && !strcmp(argv[index], "--jit"))
        {
            jit = true;
            ++index;
        }
#endif
        else if (command == RUN && !strcmp(argv[index], "--profile"))
        {
            profiling = true;
            ++index;
        }
#ifdef ATOM_CLI_NATIVE
        else if (command == BUILD && !debug && !strcmp(argv[index], "--strip"))
        {
            strip = true;
            ++index;
        }
        else if (command == BUILD && !strip && !strcmp(argv[index], "--debug"))
        {
            debug = true;
            ++index;
        }
#endif
        else if ((command == COMPILE || packaged_output) && !strcmp(argv[index], "-o") && index + 1 < argc &&
                 !output)
        {
            output = argv[index + 1];
            index += 2;
        }
        else if ((command == RUN || packaged_output) && !strcmp(argv[index], "--module-path") &&
                 index + 1 < argc)
        {
            options[package.paths.count++] = argv[index + 1];
            index += 2;
        }
        else if ((command == RUN || packaged_output) && !strcmp(argv[index], "--project") && index + 1 < argc &&
                 !project)
        {
            project = argv[index + 1];
            index += 2;
        }
        else if (packaged_output && !strcmp(argv[index], "--resource") && index + 1 < argc)
        {
            options[(size_t)argc + package.resource_count++] = argv[index + 1];
            index += 2;
        }
        else
        {
            free(options);
            usage(stderr);
            return 2;
        }
    }
    if (packaged_output && !output)
    {
        free(options);
        usage(stderr);
        return 2;
    }
    char *path = atom_file_canonical(input);
    char *bytes;
    size_t length;
    if (!path || !atom_file_read(path, &bytes, &length))
    {
        fprintf(stderr, "%s: cannot read input\n", input);
        free(options);
        free(path);
        return 1;
    }
    size_t explicit_paths = 0;
    if (project && !project_load(project, &package.paths, &explicit_paths))
    {
        free(options);
        free(path);
        free(bytes);
        return 1;
    }
#ifdef ATOM_CLI_NATIVE
    if (command == BUILD && !compiler_prepare())
    {
        fputs("error: cannot prepare native build process handling\n", stderr);
        if (project)
        {
            project_free(&package.paths, explicit_paths);
        }
        free(options);
        free(path);
        free(bytes);
        return native_build_exit(1);
    }
#endif
    AtomVM *vm = new_vm(jit, argc - index, argv + index, &package.paths, NULL);
    if (!vm)
    {
        fputs("error: cannot initialize Atom\n", stderr);
        if (project)
        {
            project_free(&package.paths, explicit_paths);
        }
        free(options);
        free(path);
        free(bytes);
#ifdef ATOM_CLI_NATIVE
        if (command == BUILD)
        {
            return native_build_exit(1);
        }
#endif
        return 1;
    }
    if (command == FORMAT)
    {
        AtomSource source = { path, bytes, length };
        AtomStatus status = atom_format_source(vm, &source, file_write, stdout);
        if (status != ATOM_OK)
        {
            diagnostic(vm, path, bytes, length);
        }
        atom_vm_free(vm);
        free(options);
        free(path);
        free(bytes);
        return status == ATOM_OK ? 0 : 1;
    }
    AtomProgram *program = NULL;
    bool binary = command == DISASSEMBLE || ends_with(input, ".atomb");
    AtomSource source = { path, bytes, length };
    AtomStatus status = binary ? atom_decode(vm, bytes, length, &program) : atom_compile(vm, &source, &program);
    bool ok = status == ATOM_OK;
    if (ok && command == RUN)
    {
        if (profiling)
        {
            atom_profile_enable(vm, true);
        }
        status = atom_run(vm, program, NULL);
        ok = status == ATOM_OK;
        if (profiling)
        {
            AtomProfile profile;
            if (atom_profile_read(vm, &profile))
            {
                fprintf(stderr,
                        "instructions=%" PRIu64 " jit_compilations=%" PRIu64 " jit_entries=%" PRIu64
                        " aot_entries=%" PRIu64 " native_instructions=%" PRIu64 " runtime_steps=%" PRIu64 "\n",
                        profile.instructions,
                        profile.jit_compilations,
                        profile.jit_entries,
                        profile.aot_entries,
                        profile.native_instructions,
                        profile.runtime_steps);
            }
        }
    }
    else if (ok && command == COMPILE)
    {
        char *generated = output ? NULL : default_output(input);
        ok = (output || generated) && compile_output(program, path, output ? output : generated);
        free(generated);
    }
    else if (ok && packaged_output)
    {
        char *destination = atom_file_canonical(output);
        if (destination && file_same_path(destination, path))
        {
            fputs("error: output would overwrite the input\n", stderr);
            ok = false;
        }
        else
        {
            AtomNativePackage application;
            ok = package_create(vm, program, &package, command == PUBLISH, &application);
            if (ok && command == EMIT_C)
            {
                ok = package_emit_c(program, &application, output);
            }
#ifdef ATOM_CLI_NATIVE
            else if (ok && command == BUILD)
            {
                ok = native_build(program, &application, output, strip, debug);
            }
#endif
#ifdef ATOM_CLI_PUBLISH
            else if (ok)
            {
                ok = bundle_publish(application.data, application.size, path, output);
            }
#endif
            if (!ok && atom_diagnostic(vm)->status != ATOM_OK)
            {
                status = atom_diagnostic(vm)->status;
            }
            bool report_failure = !ok && status == ATOM_OK;
#ifdef ATOM_CLI_NATIVE
            if (command == BUILD && compiler_interrupted())
            {
                report_failure = false;
            }
#endif
            if (report_failure)
            {
                fprintf(stderr, "%s: cannot write application output\n", output);
            }
            package_dispose(&application);
        }
        free(destination);
    }
    else if (ok && command == DISASSEMBLE)
    {
        status = atom_disassemble(program, file_write, stdout);
        ok = status == ATOM_OK;
    }
    if (status != ATOM_OK)
    {
        diagnostic(vm, path, binary ? NULL : bytes, length);
    }
    atom_program_free(program);
    atom_vm_free(vm);
    if (project)
    {
        project_free(&package.paths, explicit_paths);
    }
    free(options);
    free(path);
    free(bytes);
#ifdef ATOM_CLI_NATIVE
    if (command == BUILD)
    {
        return native_build_exit(ok ? 0 : 1);
    }
#endif
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    (void)argc;
    (void)argv;
    return atom_windows_main(atom_main);
#else
    return atom_main(argc, argv);
#endif
}

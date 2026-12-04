#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#include "build.h"

#ifdef _WIN32
#include "common/win_encoding.h"
#include <string.h>

static wchar_t *command_line(char *const args[])
{
    size_t capacity = 1;
    for (size_t i = 0; args[i]; ++i)
    {
        size_t length = strlen(args[i]);
        if (capacity > SIZE_MAX - 3 || length > (SIZE_MAX - capacity - 3) / 2)
        {
            return NULL;
        }
        capacity += length * 2 + 3;
    }
    char *text = malloc(capacity);
    if (!text)
    {
        return NULL;
    }
    char *out = text;
    for (size_t i = 0; args[i]; ++i)
    {
        if (i)
        {
            *out++ = ' ';
        }
        *out++ = '"';
        const char *arg = args[i];
        for (;;)
        {
            size_t slashes = 0;
            while (*arg == '\\')
            {
                ++slashes;
                ++arg;
            }
            size_t escaped = (*arg == '"' || !*arg) ? slashes * 2 : slashes;
            memset(out, '\\', escaped);
            out += escaped;
            if (!*arg)
            {
                break;
            }
            if (*arg == '"')
            {
                *out++ = '\\';
            }
            *out++ = *arg++;
        }
        *out++ = '"';
    }
    *out = 0;
    wchar_t *wide = win_wide(text);
    free(text);
    return wide;
}

unsigned compiler_parallelism(void)
{
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    return system.dwNumberOfProcessors ? system.dwNumberOfProcessors : 1;
}

bool compiler_start(const char *compiler, char *const args[], CompilerProcess *child)
{
    wchar_t *command = command_line(args);
    if (!command)
    {
        return false;
    }
    STARTUPINFOW startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION process;
    bool started = CreateProcessW(NULL, command, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &process);
    free(command);
    if (!started)
    {
        fprintf(stderr, "%s: could not start C compiler\n", compiler);
        return false;
    }
    CloseHandle(process.hThread);
    *child = process.hProcess;
    return true;
}

static bool compiler_exit(CompilerProcess child)
{
    DWORD code;
    bool ok = GetExitCodeProcess(child, &code) && code == 0;
    CloseHandle(child);
    return ok;
}

bool compiler_wait(const char *compiler, CompilerProcess child)
{
    (void)compiler;
    if (WaitForSingleObject(child, INFINITE) == WAIT_OBJECT_0)
    {
        return compiler_exit(child);
    }
    CloseHandle(child);
    return false;
}

bool compiler_wait_next(const char *compiler,
                        const CompilerProcess *children,
                        unsigned count,
                        unsigned *finished)
{
    (void)compiler;
    DWORD slot = WaitForMultipleObjects(count, children, FALSE, INFINITE) - WAIT_OBJECT_0;
    if (slot >= count)
    {
        return false;
    }
    *finished = slot;
    return compiler_exit(children[slot]);
}
#else
#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sched.h>
#endif

unsigned compiler_parallelism(void)
{
#ifdef __linux__
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0)
    {
        int count = CPU_COUNT(&allowed);
        return count > 0 ? (unsigned)count : 1;
    }
#endif
    long count = sysconf(_SC_NPROCESSORS_ONLN);
    return count > 0 ? (unsigned)count : 1;
}

bool compiler_start(const char *compiler, char *const args[], CompilerProcess *child)
{
    pid_t pid = fork();
    if (pid < 0)
    {
        return false;
    }
    if (!pid)
    {
        execvp(compiler, args);
        _exit(127);
    }
    *child = pid;
    return true;
}

static pid_t wait_child(pid_t child, int *result)
{
    pid_t waited;
    do
    {
        waited = waitpid(child, result, 0);
    } while (waited < 0 && errno == EINTR);
    return waited;
}

static bool compiler_exit(const char *compiler, int result)
{
    if (!WIFEXITED(result))
    {
        return false;
    }
    if (WEXITSTATUS(result) == 127)
    {
        fprintf(stderr, "%s: C compiler unavailable\n", compiler);
    }
    return WEXITSTATUS(result) == 0;
}

bool compiler_wait(const char *compiler, CompilerProcess child)
{
    int result;
    return wait_child(child, &result) > 0 && compiler_exit(compiler, result);
}

bool compiler_wait_next(const char *compiler,
                        const CompilerProcess *children,
                        unsigned count,
                        unsigned *finished)
{
    int result;
    // Native build runs in the CLI, which only has compiler children at this point.
    pid_t child = wait_child(-1, &result);
    if (child < 0)
    {
        return false;
    }
    for (unsigned i = 0; i < count; ++i)
    {
        if (children[i] == child)
        {
            *finished = i;
            return compiler_exit(compiler, result);
        }
    }
    return false;
}
#endif

bool compiler_run(const char *compiler, char *const args[])
{
    CompilerProcess child;
    return compiler_start(compiler, args, &child) && compiler_wait(compiler, child);
}

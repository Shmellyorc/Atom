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

bool compiler_run(const char *compiler, char *const args[])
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
    DWORD code;
    bool ok = WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 &&
              GetExitCodeProcess(process.hProcess, &code) && code == 0;
    CloseHandle(process.hProcess);
    return ok;
}
#else
#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>

bool compiler_run(const char *compiler, char *const args[])
{
    pid_t child = fork();
    if (child < 0)
    {
        return false;
    }
    if (!child)
    {
        execvp(compiler, args);
        _exit(127);
    }
    int result;
    pid_t waited;
    do
    {
        waited = waitpid(child, &result, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited < 0 || !WIFEXITED(result))
    {
        return false;
    }
    if (WEXITSTATUS(result) == 127)
    {
        fprintf(stderr, "%s: C compiler unavailable\n", compiler);
    }
    return WEXITSTATUS(result) == 0;
}
#endif

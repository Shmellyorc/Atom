#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#else
#include <unistd.h>
#endif

static int worker(const char *label)
{
#ifdef _WIN32
    unsigned long id = GetCurrentProcessId();
#else
    unsigned long id = (unsigned long)getpid();
    signal(SIGTERM, SIG_IGN);
#endif
    char filename[32];
    snprintf(filename, sizeof(filename), "%s.pid", label);
    FILE *ready = fopen(filename, "w");
    if (!ready)
    {
        return 2;
    }
    fprintf(ready, "%lu\n", id);
    fclose(ready);
#ifdef _WIN32
    Sleep(30000);
#else
    sleep(30);
#endif
    return 2;
}

static int start_worker(const char *label)
{
#ifdef _WIN32
    wchar_t executable[32768], command[32768];
    DWORD length = GetModuleFileNameW(NULL, executable, sizeof(executable) / sizeof(*executable));
    if (!length || length >= sizeof(executable) / sizeof(*executable) ||
        swprintf(command, sizeof(command) / sizeof(*command), L"\"%ls\" --worker %hs", executable, label) < 0)
    {
        return 2;
    }
    STARTUPINFOW startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION process;
    if (!CreateProcessW(executable, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process))
    {
        return 2;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
#else
    pid_t child = fork();
    if (child < 0)
    {
        return 2;
    }
    if (!child)
    {
        _exit(worker(label));
    }
#endif
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--worker"))
    {
        return worker(argv[2]);
    }
#ifdef _WIN32
    if (argc == 3 && !strcmp(argv[1], "--interrupt"))
    {
        DWORD target = (DWORD)strtoul(argv[2], NULL, 10);
        if (!AttachConsole(target) || !SetConsoleCtrlHandler(NULL, TRUE) ||
            !GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0))
        {
            return 2;
        }
        GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
        return 0;
    }
#endif
    const char *stage = getenv("ATOM_BUILD_TEST"), *part = NULL;
    const char option[] = "-DATOM_NATIVE_PART=";
    for (int i = 1; i < argc; ++i)
    {
        if (!strncmp(argv[i], option, sizeof(option) - 1))
        {
            part = argv[i] + sizeof(option) - 1;
        }
    }
    if (!stage)
    {
        return 2;
    }
    if (!strcmp(stage, "compiler-error"))
    {
        return 3;
    }
    if (!strcmp(stage, "link-error"))
    {
        return part ? 0 : 3;
    }
    if (part && !strcmp(stage, "link"))
    {
        return 0;
    }
    char label[16];
    snprintf(label, sizeof(label), "child-%s", part ? part : "link");
    int result = start_worker(label);
    if (result || (part && !strcmp(part, "0") && !strcmp(stage, "linger")))
    {
        return result;
    }
    return worker(part ? part : "link");
}

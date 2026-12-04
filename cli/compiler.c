#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#include "build.h"
#include "aot/partition.h"

static CompilerProcess started[AOT_MAX_PARTITIONS + 1];
static unsigned started_count;
static bool interruptible, interrupted;

#ifdef _WIN32
#include "common/win_encoding.h"
#include <string.h>

static HANDLE compiler_job;
static volatile LONG cancel_requested;

static BOOL WINAPI console_interrupt(DWORD code)
{
    if (code != CTRL_C_EVENT && code != CTRL_BREAK_EVENT)
    {
        return FALSE;
    }
    InterlockedExchange(&cancel_requested, 1);
    return TRUE;
}

bool compiler_prepare(void)
{
    compiler_job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { 0 };
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!compiler_job ||
        !SetInformationJobObject(compiler_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
        !SetConsoleCtrlHandler(console_interrupt, TRUE))
    {
        return false;
    }
    SetConsoleCtrlHandler(NULL, FALSE);
    interruptible = true;
    return true;
}

bool compiler_interrupted(void)
{
    if (interruptible && InterlockedCompareExchange(&cancel_requested, 0, 0))
    {
        interrupted = true;
    }
    return interrupted;
}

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
    if (compiler_interrupted() || started_count == sizeof(started) / sizeof(*started))
    {
        return false;
    }
    wchar_t *command = command_line(args);
    if (!command)
    {
        return false;
    }
    STARTUPINFOW startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION process;
    bool created = CreateProcessW(NULL,
                                  command,
                                  NULL,
                                  NULL,
                                  TRUE,
                                  CREATE_SUSPENDED | CREATE_NEW_PROCESS_GROUP,
                                  NULL,
                                  NULL,
                                  &startup,
                                  &process);
    free(command);
    if (!created)
    {
        fprintf(stderr, "%s: could not start C compiler\n", compiler);
        return false;
    }
    // Contain the compiler before it can spawn a child.
    bool launched =
        AssignProcessToJobObject(compiler_job, process.hProcess) && ResumeThread(process.hThread) != (DWORD)-1;
    CloseHandle(process.hThread);
    if (!launched)
    {
        TerminateProcess(process.hProcess, ERROR_CANCELLED);
        WaitForSingleObject(process.hProcess, INFINITE);
        CloseHandle(process.hProcess);
        fprintf(stderr, "%s: could not supervise C compiler\n", compiler);
        return false;
    }
    *child = process.hProcess;
    started[started_count++] = *child;
    return true;
}

static bool compiler_exit(CompilerProcess child)
{
    DWORD code;
    return GetExitCodeProcess(child, &code) && code == 0;
}

void compiler_finish(void)
{
    if (compiler_job)
    {
        if (TerminateJobObject(compiler_job, ERROR_CANCELLED))
        {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting;
            while (
                QueryInformationJobObject(
                    compiler_job, JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), NULL) &&
                accounting.ActiveProcesses)
            {
                Sleep(1);
            }
        }
        CloseHandle(compiler_job);
        compiler_job = NULL;
    }
    for (unsigned i = 0; i < started_count; ++i)
    {
        WaitForSingleObject(started[i], INFINITE);
        CloseHandle(started[i]);
    }
    started_count = 0;
}

bool compiler_wait_next(const char *compiler,
                        const CompilerProcess *children,
                        unsigned count,
                        unsigned *finished)
{
    (void)compiler;
    while (!compiler_interrupted())
    {
        DWORD result = WaitForMultipleObjects(count, children, FALSE, 25);
        if (result == WAIT_TIMEOUT)
        {
            continue;
        }
        DWORD slot = result - WAIT_OBJECT_0;
        if (slot >= count)
        {
            return false;
        }
        *finished = slot;
        return compiler_exit(children[slot]);
    }
    return false;
}
#else
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sched.h>
#endif

static sigset_t build_signals, child_mask;

static void child_exited(int signal_number)
{
    (void)signal_number;
}

bool compiler_prepare(void)
{
    // Initialize before creating the VM so collector threads inherit the blocked signals.
    sigemptyset(&build_signals);
    sigaddset(&build_signals, SIGINT);
    sigaddset(&build_signals, SIGCHLD);
    if (sigprocmask(SIG_BLOCK, &build_signals, &child_mask) != 0)
    {
        return false;
    }
    sigdelset(&child_mask, SIGINT);
    sigdelset(&child_mask, SIGCHLD);
    struct sigaction action = { .sa_handler = child_exited };
    sigemptyset(&action.sa_mask);
    // A caught SIGCHLD retains exit statuses and supplies a notification to sigwait.
    if (sigaction(SIGCHLD, &action, NULL) != 0)
    {
        return false;
    }
    action.sa_handler = SIG_DFL;
    if (sigaction(SIGINT, &action, NULL) != 0)
    {
        return false;
    }
    interruptible = true;
    return true;
}

bool compiler_interrupted(void)
{
    sigset_t pending;
    if (interruptible && sigpending(&pending) == 0 && sigismember(&pending, SIGINT) == 1)
    {
        interrupted = true;
    }
    return interrupted;
}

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
    if (compiler_interrupted() || started_count == sizeof(started) / sizeof(*started))
    {
        return false;
    }
    pid_t pid = fork();
    if (pid < 0)
    {
        return false;
    }
    if (!pid)
    {
        if (setpgid(0, 0) != 0 || sigprocmask(SIG_SETMASK, &child_mask, NULL) != 0)
        {
            _exit(126);
        }
        execvp(compiler, args);
        _exit(127);
    }
    started[started_count++] = pid;
    // Either the parent or child establishes the group before cancellation can use it.
    if (setpgid(pid, pid) != 0 && errno != EACCES && errno != ESRCH)
    {
        kill(pid, SIGKILL);
        return false;
    }
    *child = pid;
    return true;
}

void compiler_finish(void)
{
    if (started_count && compiler_interrupted())
    {
        for (unsigned i = 0; i < started_count; ++i)
        {
            kill(-started[i], SIGTERM);
        }
        // Give the tools a short opportunity to release their own temporary files.
        struct timespec grace = { .tv_nsec = 100 * 1000 * 1000 };
        nanosleep(&grace, NULL);
    }
    for (unsigned i = 0; i < started_count; ++i)
    {
        // The unreaped leader keeps its ID reserved until the whole group has been signaled.
        kill(-started[i], SIGKILL);
    }
    for (unsigned i = 0; i < started_count; ++i)
    {
        while (waitpid(started[i], NULL, 0) < 0 && errno == EINTR)
        {
        }
    }
    started_count = 0;
}

static bool compiler_exit(const char *compiler, const siginfo_t *result)
{
    if (result->si_code != CLD_EXITED)
    {
        return false;
    }
    if (result->si_status == 127)
    {
        fprintf(stderr, "%s: C compiler unavailable\n", compiler);
    }
    return result->si_status == 0;
}

bool compiler_wait_next(const char *compiler,
                        const CompilerProcess *children,
                        unsigned count,
                        unsigned *finished)
{
    while (!compiler_interrupted())
    {
        for (unsigned i = 0; i < count; ++i)
        {
            siginfo_t result = { 0 };
            int waited;
            do
            {
                waited = waitid(P_PID, (id_t)children[i], &result, WEXITED | WNOHANG | WNOWAIT);
            } while (waited < 0 && errno == EINTR);
            if (waited < 0)
            {
                return false;
            }
            if (result.si_pid)
            {
                *finished = i;
                return compiler_exit(compiler, &result);
            }
        }
        int notification;
        if (sigwait(&build_signals, &notification) != 0)
        {
            return false;
        }
        if (notification == SIGINT)
        {
            interrupted = true;
        }
    }
    return false;
}
#endif

bool compiler_commit(void)
{
    bool ready = !compiler_interrupted();
    // Publication is an atomic replacement. Interrupts after this point cannot undo it.
    interruptible = false;
    return ready;
}

bool compiler_wait(const char *compiler, CompilerProcess child)
{
    unsigned finished;
    return compiler_wait_next(compiler, &child, 1, &finished);
}

bool compiler_run(const char *compiler, char *const args[])
{
    CompilerProcess child;
    return compiler_start(compiler, args, &child) && compiler_wait(compiler, child);
}

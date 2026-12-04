#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        return 2;
    }
    struct timespec start, end;
    if (clock_gettime(CLOCK_MONOTONIC, &start))
    {
        return 2;
    }
    pid_t pid = fork();
    if (pid < 0)
    {
        return 2;
    }
    if (pid == 0)
    {
        execvp(argv[1], argv + 1);
        perror(argv[1]);
        _exit(127);
    }
    struct rusage usage;
    int status;
    pid_t result;
    do
    {
        result = wait4(pid, &status, 0, &usage);
    } while (result < 0 && errno == EINTR);
    if (result != pid || clock_gettime(CLOCK_MONOTONIC, &end))
    {
        return 2;
    }
    uint64_t nanoseconds =
        (uint64_t)(end.tv_sec - start.tv_sec) * 1000000000 + (uint64_t)(end.tv_nsec - start.tv_nsec);
    fprintf(stderr, "measurement %llu %ld\n", (unsigned long long)nanoseconds, usage.ru_maxrss);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

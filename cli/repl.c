#include "repl.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

typedef struct
{
    char *data;
    size_t length, capacity;
} Input;

static bool terminal(void)
{
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

static int line(Input *input)
{
    int byte;
    while ((byte = fgetc(stdin)) != EOF)
    {
        if (input->length == input->capacity)
        {
            if (input->capacity > SIZE_MAX / 2)
            {
                return -1;
            }
            size_t size = input->capacity ? input->capacity * 2 : 256;
            char *next = realloc(input->data, size);
            if (!next)
            {
                return -1;
            }
            input->data = next;
            input->capacity = size;
        }
        input->data[input->length++] = (char)byte;
        if (byte == '\n')
        {
            return 1;
        }
    }
    return ferror(stdin) ? -1 : 0;
}

static bool blank(const char *text, size_t length)
{
    for (size_t i = 0; i < length; ++i)
    {
        if (text[i] != ' ' && text[i] != '\t' && text[i] != '\r' && text[i] != '\n')
        {
            return false;
        }
    }
    return true;
}

static bool quit(const char *text, size_t length)
{
    return (length == 5 && !memcmp(text, ".quit", 5)) || (length == 6 && !memcmp(text, ".quit\n", 6)) ||
           (length == 7 && !memcmp(text, ".quit\r\n", 7));
}

int repl_run(AtomVM *vm)
{
    bool tty = terminal(), failed = false, multiline = false;
    Input input = { 0 };
    if (tty)
    {
        printf("Atom %s   .quit to exit\n", ATOM_VERSION);
    }
    for (;;)
    {
        if (tty)
        {
            fputs(multiline ? "... " : ">>> ", stdout);
            fflush(stdout);
        }
        size_t start = input.length;
        int read = line(&input);
        if (read < 0)
        {
            failed = true;
            break;
        }
        if (!input.length && !read)
        {
            break;
        }
        if (!start && quit(input.data, input.length))
        {
            break;
        }
        AtomSource source = { "<repl>", input.data, input.length };
        if (read && atom_source_continues(vm, &source))
        {
            multiline = true;
            continue;
        }
        if (read && multiline && !blank(input.data + start, input.length - start))
        {
            continue;
        }
        AtomValue result;
        AtomStatus status = atom_eval_interactive(vm, &source, &result);
        if (status == ATOM_OK && result.type != ATOM_NULL)
        {
            status = atom_write_value(result, file_write, stdout);
            if (status == ATOM_OK && fputc('\n', stdout) == EOF)
            {
                status = ATOM_IO_ERROR;
            }
        }
        if (status != ATOM_OK)
        {
            const AtomDiagnostic *error = atom_diagnostic(vm);
            if (error->line)
            {
                fprintf(stderr, "%u:%u: ", error->line, error->column);
            }
            fprintf(stderr, "error: %s\n", error->message ? error->message : "evaluation failed");
            if (error->trace)
            {
                fputs(error->trace, stderr);
            }
            failed = true;
        }
        input.length = 0;
        multiline = false;
        if (!read)
        {
            break;
        }
    }
    free(input.data);
    return failed && !tty ? 1 : 0;
}

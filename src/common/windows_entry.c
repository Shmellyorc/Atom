#include "atom_native.h"
#include "win_encoding.h"
#include <shellapi.h>

int atom_windows_main(int (*entry)(int, char **))
{
    int argc;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!wide)
    {
        return 1;
    }
    char **argv = calloc((size_t)argc + 1, sizeof(*argv));
    int converted = 0;
    while (argv && converted < argc && (argv[converted] = win_utf8(wide[converted])))
    {
        ++converted;
    }
    LocalFree(wide);
    int status = argv && converted == argc ? entry(argc, argv) : 1;
    for (int i = 0; i < converted; ++i)
    {
        free(argv[i]);
    }
    free(argv);
    return status;
}

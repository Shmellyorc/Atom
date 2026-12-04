#include "file.h"

typedef struct
{
    const char *text;
    size_t length;
} Segment;
typedef struct
{
    const char *source;
    Segment root, *parts;
    size_t count, capacity;
    bool windows, absolute;
} Path;

static bool separator(bool windows, char c)
{
    return c == '/' || (windows && c == '\\');
}
static bool drive(const char *text)
{
    unsigned char c = (unsigned char)text[0];
    return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) && text[1] == ':';
}

static bool platform_windows(void)
{
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

static AtomStatus style(AtomVM *vm, AtomValue text, bool *windows)
{
    const char *name;
    size_t length;
    if (!atom_string_bytes(text, &name, &length))
    {
        return atom_error(vm, "path style must be unix or windows");
    }
    if (length == 4 && !memcmp(name, "unix", 4))
    {
        *windows = false;
    }
    else if (length == 7 && !memcmp(name, "windows", 7))
    {
        *windows = true;
    }
    else
    {
        return atom_error(vm, "path style must be unix or windows");
    }
    return ATOM_OK;
}

static AtomStatus parse_path(AtomVM *vm, const char *text, bool windows, Path *out)
{
    *out = (Path){ .source = text, .windows = windows };
    size_t at = 0;
    if (windows && separator(windows, text[0]) && separator(windows, text[1]))
    {
        at = 2;
        for (unsigned i = 0; i < 2; ++i)
        {
            size_t begin = at;
            while (text[at] && !separator(windows, text[at]))
            {
                ++at;
            }
            if (begin == at)
            {
                return atom_error(vm, "UNC paths require server and share names");
            }
            if (i == 0 && text[at])
            {
                ++at;
            }
        }
        out->absolute = true;
        out->root = (Segment){ text, at };
    }
    else if (windows && drive(text))
    {
        at = 2;
        out->root = (Segment){ text, at };
    }
    if (separator(windows, text[at]))
    {
        out->absolute = true;
        while (separator(windows, text[at]))
        {
            ++at;
        }
    }
    while (text[at])
    {
        size_t start = at;
        while (text[at] && !separator(windows, text[at]))
        {
            ++at;
        }
        Segment segment = { text + start, at - start };
        while (separator(windows, text[at]))
        {
            ++at;
        }
        if (segment.length == 1 && segment.text[0] == '.')
        {
            continue;
        }
        if (segment.length == 2 && !memcmp(segment.text, "..", 2))
        {
            if (out->count)
            {
                Segment previous = out->parts[out->count - 1];
                if (previous.length != 2 || memcmp(previous.text, "..", 2))
                {
                    --out->count;
                    continue;
                }
            }
            if (out->absolute)
            {
                continue;
            }
        }
        if (!mem_grow((void **)&out->parts, &out->capacity, out->count + 1, sizeof(*out->parts), false))
        {
            return ATOM_NO_MEMORY;
        }
        out->parts[out->count++] = segment;
    }
    return ATOM_OK;
}

static bool render(const Path *path, size_t count, Buffer *buffer)
{
    char slash = path->windows ? '\\' : '/';
    for (size_t i = 0; i < path->root.length; ++i)
    {
        char c = path->root.text[i];
        if (separator(path->windows, c))
        {
            c = slash;
        }
        if (!buf_write(buffer, &c, 1))
        {
            return false;
        }
    }
    if (path->absolute && !buf_write(buffer, &slash, 1))
    {
        return false;
    }
    for (size_t i = 0; i < count; ++i)
    {
        if (i && !buf_write(buffer, &slash, 1))
        {
            return false;
        }
        if (!buf_write(buffer, path->parts[i].text, path->parts[i].length))
        {
            return false;
        }
    }
    return buffer->length || buf_write(buffer, ".", 1);
}

static bool equal_part(Segment first, Segment second, bool windows)
{
    if (first.length != second.length)
    {
        return false;
    }
    for (size_t i = 0; i < first.length; ++i)
    {
        unsigned char a = (unsigned char)first.text[i], b = (unsigned char)second.text[i];
        if (windows)
        {
            if (a >= 'A' && a <= 'Z')
            {
                a += 'a' - 'A';
            }
            if (b >= 'A' && b <= 'Z')
            {
                b += 'a' - 'A';
            }
            if (separator(true, (char)a))
            {
                a = '\\';
            }
            if (separator(true, (char)b))
            {
                b = '\\';
            }
        }
        if (a != b)
        {
            return false;
        }
    }
    return true;
}

static AtomStatus absolute(AtomVM *vm, const char *text, bool windows, Path *path)
{
    AtomStatus status = parse_path(vm, text, windows, path);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (path->absolute && (!windows || path->root.length))
    {
        return ATOM_OK;
    }
    if (!vm->config.allow_files && !vm->config.allow_process)
    {
        return atom_error(vm, "absolute path resolution requires access to the working directory");
    }
    if (windows != platform_windows() || (windows && path->root.length))
    {
        return atom_error(vm, "path requires an explicit absolute base in the requested style");
    }
    size_t size = 4096;
    char *cwd = mem_atomic(size);
    if (!cwd)
    {
        return ATOM_NO_MEMORY;
    }
    int result = uv_cwd(cwd, &size);
    if (result == UV_ENOBUFS)
    {
        cwd = mem_atomic(size);
        if (!cwd)
        {
            return ATOM_NO_MEMORY;
        }
        result = uv_cwd(cwd, &size);
    }
    if (result < 0)
    {
        return file_error(vm, "working directory", result);
    }
    char slash = windows ? '\\' : '/';
    if (path->absolute && windows && drive(cwd))
    {
        size = 2;
    }
    Buffer joined = { 0 };
    if (!buf_write(&joined, cwd, size) || !buf_write(&joined, &slash, 1) ||
        !buf_write(&joined, text, strlen(text)))
    {
        return ATOM_NO_MEMORY;
    }
    return parse_path(vm, joined.data, windows, path);
}

static AtomStatus inspect(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    if (argc < 1 || argc > 2)
    {
        return atom_error(vm, "path operation expects text and optional style");
    }
    char scratch[5];
    const char *text = file_text(argv[0], scratch);
    if (!text)
    {
        return atom_error(vm, "expected path text");
    }
    bool windows = platform_windows();
    AtomStatus status = argc == 2 ? style(vm, argv[1], &windows) : ATOM_OK;
    if (status != ATOM_OK)
    {
        return status;
    }
    char mode = *(const char *)ctx;
    Path path;
    status = mode == 'a' ? absolute(vm, text, windows, &path) : parse_path(vm, text, windows, &path);
    if (status != ATOM_OK)
    {
        return status;
    }
    if (mode == 'a' || mode == 'n' || mode == 'p')
    {
        Buffer rendered = { 0 };
        size_t count = path.count - (mode == 'p' && path.count);
        return render(&path, count, &rendered) ? atom_string(rendered.data, rendered.length, out)
                                               : ATOM_NO_MEMORY;
    }
    Segment base = path.count ? path.parts[path.count - 1] : (Segment){ "", 0 };
    if (mode == 'b')
    {
        return atom_string(base.text, base.length, out);
    }
    size_t dot = base.length;
    for (size_t i = base.length; i > 1; --i)
    {
        if (base.text[i - 1] == '.')
        {
            dot = i - 1;
            break;
        }
    }
    if (mode == 's')
    {
        return atom_string(base.text, dot, out);
    }
    return dot == base.length ? atom_string("", 0, out)
                              : atom_string(base.text + dot + 1, base.length - dot - 1, out);
}

static AtomStatus join(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (!argc)
    {
        return atom_error(vm, "path.join expects at least one component");
    }
    Buffer joined = { 0 };
    bool windows = platform_windows();
    char slash = windows ? '\\' : '/';
    for (size_t i = 0; i < argc; ++i)
    {
        char scratch[5];
        const char *text = file_text(argv[i], scratch);
        if (!text)
        {
            return atom_error(vm, "path component must be text");
        }
        if (!*text)
        {
            continue;
        }
        if (separator(windows, text[0]) || (windows && drive(text)))
        {
            joined.length = 0;
        }
        if (joined.length && !separator(windows, joined.data[joined.length - 1]) &&
            !buf_write(&joined, &slash, 1))
        {
            return ATOM_NO_MEMORY;
        }
        if (!buf_write(&joined, text, strlen(text)))
        {
            return ATOM_NO_MEMORY;
        }
    }
    Path path;
    AtomStatus status = parse_path(vm, joined.length ? joined.data : "", windows, &path);
    if (status != ATOM_OK)
    {
        return status;
    }
    Buffer normalized = { 0 };
    return render(&path, path.count, &normalized) ? atom_string(normalized.data, normalized.length, out)
                                                  : ATOM_NO_MEMORY;
}

static AtomStatus relative(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc < 1 || argc > 3)
    {
        return atom_error(vm, "path.relative expects target, optional base, and optional style");
    }
    char first[5], second[5];
    const char *target = file_text(argv[0], first);
    const char *base = argc >= 2 ? file_text(argv[1], second) : ".";
    if (!target || !base)
    {
        return atom_error(vm, "expected paths as text");
    }
    bool windows = platform_windows();
    AtomStatus status = argc == 3 ? style(vm, argv[2], &windows) : ATOM_OK;
    Path origin, destination;
    if (status == ATOM_OK)
    {
        status = absolute(vm, target, windows, &destination);
    }
    if (status == ATOM_OK)
    {
        status = absolute(vm, base, windows, &origin);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    Buffer rendered = { 0 };
    if (!equal_part(origin.root, destination.root, windows))
    {
        return render(&destination, destination.count, &rendered)
                   ? atom_string(rendered.data, rendered.length, out)
                   : ATOM_NO_MEMORY;
    }
    size_t shared = 0;
    while (shared < origin.count && shared < destination.count &&
           equal_part(origin.parts[shared], destination.parts[shared], windows))
    {
        ++shared;
    }
    for (size_t i = shared; i < origin.count; ++i)
    {
        if (i != shared && !buf_write(&rendered, windows ? "\\" : "/", 1))
        {
            return ATOM_NO_MEMORY;
        }
        if (!buf_write(&rendered, "..", 2))
        {
            return ATOM_NO_MEMORY;
        }
    }
    for (size_t i = shared; i < destination.count; ++i)
    {
        if (rendered.length && !buf_write(&rendered, windows ? "\\" : "/", 1))
        {
            return ATOM_NO_MEMORY;
        }
        if (!buf_write(&rendered, destination.parts[i].text, destination.parts[i].length))
        {
            return ATOM_NO_MEMORY;
        }
    }
    return rendered.length ? atom_string(rendered.data, rendered.length, out) : atom_string(".", 1, out);
}

AtomStatus path_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "join", join, NULL },         { "name", inspect, "b" },      { "stem", inspect, "s" },
        { "extension", inspect, "e" },  { "parent", inspect, "p" },    { "absolute", inspect, "a" },
        { "relative", relative, NULL }, { "normalize", inspect, "n" },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "path", module) : status;
}

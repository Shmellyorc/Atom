#include "bytes.h"
#include <utf8proc.h>
#ifdef ATOM_WITH_REGEX
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#endif

typedef struct
{
    const char *bytes;
    size_t length;
    char scalar[4];
} Text;

static bool get_text(AtomValue value, Text *out)
{
    return value_bytes(value, out->scalar, &out->bytes, &out->length);
}

static size_t text_scalars(AtomValue value)
{
    return value.type == ATOM_CHAR ? 1 : ((const String *)value.as.object)->scalars;
}

static AtomStatus codepoint(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    Text text;
    uint32_t scalar;
    if (argc != 1 || !get_text(argv[0], &text) || !text.length ||
        utf8_read(text.bytes, text.length, &scalar) != text.length)
    {
        return atom_error(vm, "text.codepoint expects one Unicode scalar");
    }
    *out = atom_int(scalar);
    return ATOM_OK;
}

static AtomStatus valid_utf8(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "text.valid_utf8 expects text or packed bytes");
    }
    ByteSpan bytes;
    AtomStatus status = bytes_read(vm, argv[0], &bytes);
    if (status == ATOM_OK)
    {
        *out = atom_bool(utf8_count((const char *)bytes.data, bytes.length, NULL));
    }
    return status;
}

static size_t search(Text input, const Text *pattern, size_t start)
{
    if (start > input.length || pattern->length > input.length - start)
    {
        return SIZE_MAX;
    }
    if (!pattern->length)
    {
        return start;
    }
    const char *at = input.bytes + start;
    size_t available = input.length - start - pattern->length + 1;
    while (available)
    {
        const char *candidate = memchr(at, (unsigned char)pattern->bytes[0], available);
        if (!candidate)
        {
            return SIZE_MAX;
        }
        if (!memcmp(candidate, pattern->bytes, pattern->length))
        {
            return (size_t)(candidate - input.bytes);
        }
        available -= (size_t)(candidate - at) + 1;
        at = candidate + 1;
    }
    return SIZE_MAX;
}

static bool whitespace(uint32_t scalar)
{
    utf8proc_category_t category = utf8proc_category((utf8proc_int32_t)scalar);
    return (scalar >= 9 && scalar <= 13) || scalar == 0x85 || category == UTF8PROC_CATEGORY_ZS ||
           category == UTF8PROC_CATEGORY_ZL || category == UTF8PROC_CATEGORY_ZP;
}

static AtomStatus mapping(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    Text text;
    if (argc != 1 || !get_text(argv[0], &text))
    {
        return atom_error(vm, "expected one text value");
    }
    char operation = *(const char *)ctx;
    char local[128];
    Buffer buffer = { .data = local, .capacity = sizeof(local) };
    size_t first = text.length, last = text.length;
    size_t scalars = 0;
    for (size_t at = 0; at < text.length;)
    {
        uint32_t scalar = (unsigned char)text.bytes[at];
        size_t width = 1;
        if (scalar >= 0x80)
        {
            width = utf8_read(text.bytes + at, text.length - at, &scalar);
        }
        if (operation == 't')
        {
            if (!whitespace(scalar))
            {
                if (first == text.length)
                {
                    first = at;
                }
                last = at + width;
            }
        }
        else
        {
            if (scalar < 0x80 && buffer.length < buffer.capacity)
            {
                if (operation == 'u' && scalar >= 'a' && scalar <= 'z')
                {
                    scalar -= 'a' - 'A';
                }
                if (operation == 'l' && scalar >= 'A' && scalar <= 'Z')
                {
                    scalar += 'a' - 'A';
                }
                buffer.data[buffer.length++] = (char)scalar;
            }
            else
            {
                char encoded[4];
                utf8proc_int32_t mapped = operation == 'u' ? utf8proc_toupper((utf8proc_int32_t)scalar)
                                                           : utf8proc_tolower((utf8proc_int32_t)scalar);
                size_t size = utf8_write(encoded, (uint32_t)mapped);
                if (!buf_write(&buffer, encoded, size))
                {
                    return ATOM_NO_MEMORY;
                }
            }
            ++scalars;
        }
        at += width;
    }
    return operation == 't' ? atom_string(text.bytes + first, last - first, out)
                            : value_string_known(buffer.data, buffer.length, scalars, out);
}

static AtomStatus edge(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    Text text, pattern;
    if (argc != 2 || !get_text(argv[0], &text) || !get_text(argv[1], &pattern))
    {
        return atom_error(vm, "expected text and a text pattern");
    }
    bool matches =
        pattern.length <= text.length &&
        !memcmp(text.bytes + (ctx ? text.length - pattern.length : 0), pattern.bytes, pattern.length);
    *out = atom_bool(matches);
    return ATOM_OK;
}

static AtomStatus
replace_all(Text text, const Text *pattern, const Text *replacement, const AtomValue *arguments, AtomValue *out)
{
    char local[128];
    Buffer buffer = { .data = local, .capacity = sizeof(local) };
    size_t matches = 0;
    size_t start = 0;
    for (;;)
    {
        size_t match = search(text, pattern, start);
        size_t end = match == SIZE_MAX ? text.length : match;
        if (!buf_write(&buffer, text.bytes + start, end - start))
        {
            return ATOM_NO_MEMORY;
        }
        if (match == SIZE_MAX)
        {
            break;
        }
        if (!buf_write(&buffer, replacement->bytes, replacement->length))
        {
            return ATOM_NO_MEMORY;
        }
        ++matches;
        start = match + pattern->length;
    }
    // A valid UTF-8 separator can only match at a scalar boundary.
    size_t scalars = text_scalars(arguments[0]) - matches * text_scalars(arguments[1]);
    scalars += matches * text_scalars(arguments[2]);
    return value_string_known(buffer.data, buffer.length, scalars, out);
}

static AtomStatus split_replace(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    bool replace = ctx != NULL;
    Text text, pattern, replacement;
    if (argc != (replace ? 3u : 2u) || !get_text(argv[0], &text) || !get_text(argv[1], &pattern) ||
        (replace && !get_text(argv[2], &replacement)) || !pattern.length)
    {
        return atom_error(vm, "expected text and a nonempty separator, with replacement text for replace");
    }
    if (replace)
    {
        return replace_all(text, &pattern, &replacement, argv, out);
    }

    AtomStatus status = table_new(ATOM_ARRAY, out);
    size_t start = 0;
    while (status == ATOM_OK)
    {
        size_t match = search(text, &pattern, start);
        size_t end = match == SIZE_MAX ? text.length : match;
        AtomValue part;
        status = atom_string(text.bytes + start, end - start, &part);
        if (status == ATOM_OK)
        {
            status = table_append(vm, *out, part);
        }
        if (match == SIZE_MAX)
        {
            break;
        }
        start = match + pattern.length;
    }
    return status;
}

static AtomStatus join(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    Text delimiter;
    if (argc != 2 || !get_text(argv[1], &delimiter))
    {
        return atom_error(vm, "text.join expects a collection and separator");
    }
    Iterator iter;
    AtomStatus status = iterator_begin(vm, argv[0], &iter);
    Buffer result = { 0 };
    bool first = true;
    while (status == ATOM_OK)
    {
        AtomValue key, item;
        bool more;
        status = iterator_next(vm, &iter, &key, &item, &more);
        if (status != ATOM_OK || !more)
        {
            break;
        }
        Text text;
        if (!get_text(item, &text))
        {
            return atom_error(vm, "text.join requires text elements");
        }
        if ((!first && !buf_write(&result, delimiter.bytes, delimiter.length)) ||
            !buf_write(&result, text.bytes, text.length))
        {
            return ATOM_NO_MEMORY;
        }
        first = false;
    }
    return status == ATOM_OK ? atom_string(result.data, result.length, out) : status;
}

static AtomStatus repeat(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    Text source;
    if (argc != 2 || !get_text(argv[0], &source) || argv[1].type != ATOM_INT || argv[1].as.integer < 0)
    {
        return atom_error(vm, "text.repeat expects text and a nonnegative count");
    }
    uint64_t count = (uint64_t)argv[1].as.integer;
    if (!source.length || !count)
    {
        return atom_string("", 0, out);
    }
    if (count > SIZE_MAX / source.length)
    {
        return ATOM_NO_MEMORY;
    }
    size_t total = (size_t)count * source.length;
    char *buffer = mem_atomic(total);
    if (!buffer)
    {
        return ATOM_NO_MEMORY;
    }
    memcpy(buffer, source.bytes, source.length);
    for (size_t used = source.length; used < total;)
    {
        size_t add = total - used < used ? total - used : used;
        memcpy(buffer + used, buffer, add);
        used += add;
    }
    size_t scalars = text_scalars(argv[0]);
    return value_string_known(buffer, total, scalars * (size_t)count, out);
}

static AtomStatus format(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    Text source;
    if (argc < 1 || !get_text(argv[0], &source))
    {
        return atom_error(vm, "text.format expects a template");
    }
    Buffer result = { 0 };
    size_t index = 1;
    for (size_t at = 0; at < source.length; ++at)
    {
        char ch = source.bytes[at];
        if (ch == '{' || ch == '}')
        {
            char next = at + 1 < source.length ? source.bytes[at + 1] : 0;
            if (next == ch)
            {
                ++at;
            }
            else if (ch == '{' && next == '}')
            {
                if (index == argc)
                {
                    return atom_error(vm, "missing text.format argument");
                }
                AtomStatus status = value_repr(argv[index++], &result);
                if (status != ATOM_OK)
                {
                    return status;
                }
                ++at;
                continue;
            }
            else
            {
                return atom_error(vm, "invalid brace in text.format template");
            }
        }
        if (!buf_write(&result, &ch, 1))
        {
            return ATOM_NO_MEMORY;
        }
    }
    if (index != argc)
    {
        return atom_error(vm, "unused text.format argument");
    }
    return atom_string(result.data, result.length, out);
}

static AtomStatus normalize(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    Text source, form;
    if (argc < 1 || argc > 2 || !get_text(argv[0], &source) || (argc == 2 && !get_text(argv[1], &form)))
    {
        return atom_error(vm, "text.normalize expects text and an optional form");
    }
    utf8proc_option_t options = UTF8PROC_STABLE | UTF8PROC_COMPOSE;
    if (argc == 2)
    {
        bool compatibility = form.length == 4 && !memcmp(form.bytes, "NFK", 3);
        bool canonical = form.length == 3 && !memcmp(form.bytes, "NF", 2);
        if (!compatibility && !canonical)
        {
            return atom_error(vm, "expected NFC, NFD, NFKC, or NFKD");
        }
        char last = form.bytes[form.length - 1];
        if (last != 'C' && last != 'D')
        {
            return atom_error(vm, "expected NFC, NFD, NFKC, or NFKD");
        }
        options = UTF8PROC_STABLE | (last == 'C' ? UTF8PROC_COMPOSE : UTF8PROC_DECOMPOSE);
        if (compatibility)
        {
            options |= UTF8PROC_COMPAT;
        }
    }
    if (source.length > PTRDIFF_MAX)
    {
        return ATOM_NO_MEMORY;
    }
    utf8proc_uint8_t *result;
    utf8proc_ssize_t length =
        utf8proc_map((const utf8proc_uint8_t *)source.bytes, (utf8proc_ssize_t)source.length, &result, options);
    if (length < 0)
    {
        return atom_error(vm, utf8proc_errmsg(length));
    }
    AtomStatus status = atom_string((const char *)result, (size_t)length, out);
    utf8proc_free(result);
    return status;
}

#ifdef ATOM_WITH_REGEX
static AtomStatus match(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    Text subject, pattern;
    if (argc != 2 || !get_text(argv[0], &subject) || !get_text(argv[1], &pattern))
    {
        return atom_error(vm, "text.match expects text and a regular expression");
    }
    int code;
    PCRE2_SIZE offset;
    pcre2_code *regex =
        pcre2_compile((PCRE2_SPTR)pattern.bytes, pattern.length, PCRE2_UTF | PCRE2_UCP, &code, &offset, NULL);
    if (!regex)
    {
        PCRE2_UCHAR message[256];
        int size = pcre2_get_error_message(code, message, sizeof(message));
        return vm_fail(vm,
                       ATOM_RUNTIME_ERROR,
                       NULL,
                       (Location){ 0 },
                       "regex at byte %zu: %s",
                       offset,
                       size >= 0 ? (const char *)message : "invalid pattern");
    }
    pcre2_match_data *data = pcre2_match_data_create_from_pattern(regex, NULL);
    pcre2_match_context *limits = pcre2_match_context_create(NULL);
    AtomStatus status = ATOM_NO_MEMORY;
    if (data && limits)
    {
        pcre2_set_match_limit(limits, 100000);
        pcre2_set_depth_limit(limits, 256);
        code = pcre2_match(regex, (PCRE2_SPTR)subject.bytes, subject.length, 0, 0, data, limits);
        if (code == PCRE2_ERROR_NOMATCH)
        {
            *out = atom_null();
            status = ATOM_OK;
        }
        else if (code < 0)
        {
            status = atom_error(vm, "regular expression matching failed or exceeded its limit");
        }
        else
        {
            status = table_new(ATOM_ARRAY, out);
            PCRE2_SIZE *positions = pcre2_get_ovector_pointer(data);
            uint32_t groups = pcre2_get_ovector_count(data);
            for (uint32_t i = 0; i < groups && status == ATOM_OK; ++i)
            {
                AtomValue capture = atom_null();
                if (positions[2 * i] != PCRE2_UNSET)
                {
                    status = atom_string(
                        subject.bytes + positions[2 * i], positions[2 * i + 1] - positions[2 * i], &capture);
                }
                if (status == ATOM_OK)
                {
                    status = table_append(vm, *out, capture);
                }
            }
        }
    }
    pcre2_match_context_free(limits);
    pcre2_match_data_free(data);
    pcre2_code_free(regex);
    return status;
}
#endif

AtomStatus text_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "upper", mapping, "u" },
        { "lower", mapping, "l" },
        { "trim", mapping, "t" },
        { "starts", edge, NULL },
        { "ends", edge, "ends" },
        { "split", split_replace, NULL },
        { "replace", split_replace, "replace" },
        { "join", join, NULL },
        { "repeat", repeat, NULL },
        { "format", format, NULL },
        { "normalize", normalize, NULL },
        { "codepoint", codepoint, NULL },
        { "valid_utf8", valid_utf8, NULL },
#ifdef ATOM_WITH_REGEX
        { "match", match, NULL },
#endif
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "text", module) : status;
}

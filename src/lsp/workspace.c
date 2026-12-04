#include "lsp.h"
#include "common/files_internal.h"
#include "project.h"
#include <stdlib.h>
#include <uv.h>

#define ROOT_LIMIT 32
#define DIR_LIMIT 2048
#define INDEX_FILE_LIMIT 4096

typedef struct
{
    const char *path, *relative;
    unsigned depth;
} Directory;

struct Index
{
    const char *roots[ROOT_LIMIT];
    size_t root_count;
    Directory todo[DIR_LIMIT], current;
    size_t head, tail, files;
    uv_dir_t *dir;
};

static bool equals_path(const char *a, const char *b)
{
#ifdef _WIN32
    return a && b && !_stricmp(a, b);
#else
    return a && b && !strcmp(a, b);
#endif
}

static const char *canonical(const char *path)
{
    if (!path)
    {
        return NULL;
    }
    uv_fs_t req;
    int result = uv_fs_realpath(NULL, &req, path, NULL);
    const char *full = result == 0 ? mem_text(req.ptr, strlen(req.ptr)) : NULL;
    uv_fs_req_cleanup(&req);
    if (!full)
    {
#ifdef _WIN32
        char *native = atom_file_canonical(path);
        if (native)
        {
            full = mem_text(native, strlen(native));
            free(native);
        }
#endif
        if (!full)
        {
            full = path;
        }
    }
#ifdef _WIN32
    char *normalized = mem_text(full, strlen(full));
    if (!normalized)
    {
        return NULL;
    }
    for (char *p = normalized; *p; ++p)
    {
        if (*p == '\\')
        {
            *p = '/';
        }
    }
    return normalized;
#else
    return full;
#endif
}

static const char *join(const char *dir, const char *name)
{
    Buffer path = { 0 };
    return buf_format(&path, "%s%s%s", dir, *dir && dir[strlen(dir) - 1] != '/' ? "/" : "", name) ? path.data
                                                                                                  : NULL;
}

static const char *parent(const char *path)
{
    const char *slash = strrchr(path, '/');
    if (!slash || slash == path)
    {
        return slash && slash[1] ? "/" : NULL;
    }
#ifdef _WIN32
    if (slash == path + 2 && path[1] == ':')
    {
        return slash[1] ? mem_text(path, 3) : NULL;
    }
#endif
    return mem_text(path, (size_t)(slash - path));
}

static bool beneath(const char *path, const char *root)
{
    size_t length = strlen(root);
#ifdef _WIN32
    bool same = !_strnicmp(path, root, length);
#else
    bool same = !strncmp(path, root, length);
#endif
    return same && (root[length - 1] == '/' || path[length] == '/' || !path[length]);
}

static Document *find_path(Server *s, const char *path)
{
    if (!path)
    {
        return NULL;
    }
    for (size_t i = 0; i < s->doc_count; ++i)
    {
        if (equals_path(s->docs[i]->path, path))
        {
            return s->docs[i];
        }
    }
    return NULL;
}

Document *document_find(Server *s, const char *uri)
{
    if (!uri)
    {
        return NULL;
    }
    for (size_t i = 0; i < s->doc_count; ++i)
    {
        if (!strcmp(s->docs[i]->uri, uri))
        {
            return s->docs[i];
        }
    }
    return find_path(s, canonical(uri_path(uri)));
}

static void remove_document(Server *s, size_t slot)
{
    Document *old = s->docs[slot];
    ++s->topology;
    for (size_t i = 0; i < s->doc_count; ++i)
    {
        Document *doc = s->docs[i];
        for (size_t j = 0; j < doc->symbol_count; ++j)
        {
            if (doc->symbols[j].imported == old)
            {
                doc->symbols[j].imported = NULL;
            }
        }
        for (size_t j = 0; j < doc->dependency_count;)
        {
            if (doc->dependencies[j] == old)
            {
                doc->dependencies[j] = doc->dependencies[--doc->dependency_count];
                doc->dependencies[doc->dependency_count] = NULL;
            }
            else
            {
                ++j;
            }
        }
    }
    s->docs[slot] = s->docs[--s->doc_count];
    s->docs[s->doc_count] = NULL;
}

static Document *add_document(Server *s, const char *uri, const char *path)
{
    if (s->doc_count >= LSP_MAX_DOCUMENTS)
    {
        size_t oldest = s->doc_count;
        for (size_t i = 0; i < s->doc_count; ++i)
        {
            if (!s->docs[i]->open && !s->docs[i]->loading &&
                (oldest == s->doc_count || s->docs[i]->used < s->docs[oldest]->used))
            {
                oldest = i;
            }
        }
        if (oldest == s->doc_count)
        {
            return NULL;
        }
        remove_document(s, oldest);
    }
    if (!mem_grow((void **)&s->docs, &s->doc_capacity, s->doc_count + 1, sizeof(Document *), false))
    {
        return NULL;
    }
    Document *doc = mem_alloc(sizeof(*doc));
    if (!doc)
    {
        return NULL;
    }
    doc->uri = mem_text(uri, strlen(uri));
    if (!doc->uri)
    {
        return NULL;
    }
    doc->path = path;
    doc->used = ++s->clock;
    s->docs[s->doc_count++] = doc;
    return doc;
}

static bool stat_path(const char *path, uv_stat_t *stat)
{
    if (!path)
    {
        return false;
    }
    uv_fs_t req;
    int result = uv_fs_stat(NULL, &req, path, NULL);
    if (!result)
    {
        *stat = req.statbuf;
    }
    uv_fs_req_cleanup(&req);
    return result == 0;
}

static bool regular(const char *path, uint64_t max_size)
{
    uv_stat_t stat;
    return stat_path(path, &stat) && (stat.st_mode & 0170000) == 0100000 && stat.st_size <= max_size;
}

static Document *load(Server *s, const char *path)
{
    Document *doc = find_path(s, path);
    if (doc && doc->text)
    {
        doc->used = ++s->clock;
        return doc;
    }
    if (!regular(path, LSP_MAX_SOURCE))
    {
        return NULL;
    }
    char *bytes;
    size_t size;
    if (!atom_file_read(path, &bytes, &size))
    {
        return NULL;
    }
    if (!doc)
    {
        const char *uri = path_uri(path);
        if (uri)
        {
            doc = add_document(s, uri, path);
        }
    }
    bool ok = doc && text_set(doc, bytes, size);
    free(bytes);
    return ok ? doc : NULL;
}

Document *document_load(Server *s, const char *uri)
{
    Document *doc = document_find(s, uri);
    if (!doc || !doc->text)
    {
        doc = load(s, canonical(uri_path(uri)));
    }
    if (doc)
    {
        doc->used = ++s->clock;
    }
    return doc;
}

static void invalidate(Server *s, Document *changed, bool topology)
{
    uint64_t generation = ++s->clock;
    if (topology)
    {
        ++s->topology;
    }
    if (changed)
    {
        changed->changed = generation;
    }
    for (size_t pass = 0; pass < s->doc_count; ++pass)
    {
        bool more = false;
        for (size_t i = 0; i < s->doc_count; ++i)
        {
            Document *doc = s->docs[i];
            if (doc->changed == generation)
            {
                continue;
            }
            for (size_t j = 0; j < doc->dependency_count; ++j)
            {
                if (doc->dependencies[j]->changed == generation)
                {
                    doc->changed = generation;
                    more = true;
                    break;
                }
            }
        }
        if (!more)
        {
            break;
        }
    }
    for (size_t i = 0; i < s->doc_count; ++i)
    {
        Document *doc = s->docs[i];
        if (doc->changed == generation || (topology && doc->open))
        {
            doc->dirty = true;
        }
    }
}

Document *document_open(Server *s, const char *uri, Json *item)
{
    Json *text = get(item, "text"), *version = get(item, "version");
    if (!uri || !yyjson_is_str(text) || !yyjson_is_int(version) || yyjson_get_len(text) > LSP_MAX_SOURCE)
    {
        return NULL;
    }
    Document *doc = document_find(s, uri);
    if (doc && doc->open)
    {
        return NULL;
    }
    if (!doc)
    {
        doc = add_document(s, uri, canonical(uri_path(uri)));
    }
    if (!doc || !text_set(doc, yyjson_get_str(text), yyjson_get_len(text)))
    {
        return NULL;
    }
    doc->uri = mem_text(uri, strlen(uri));
    doc->open = true;
    doc->version = yyjson_get_sint(version);
    invalidate(s, doc, true);
    return doc;
}

bool document_change(Server *s, Document *doc, Json *changes, Json *version)
{
    if (!doc || !doc->open || !yyjson_is_arr(changes) || !yyjson_is_int(version) ||
        yyjson_get_sint(version) <= doc->version)
    {
        return false;
    }
    Document edit = *doc;
    size_t i, n;
    Json *change;
    yyjson_arr_foreach(changes, i, n, change)
    {
        Json *value = get(change, "text"), *r = get(change, "range");
        if (!yyjson_is_str(value))
        {
            return false;
        }
        const char *text = yyjson_get_str(value);
        size_t length = yyjson_get_len(value);
        if (!r)
        {
            if (!text_set(&edit, text, length))
            {
                return false;
            }
            continue;
        }
        size_t first, last;
        if (!text_position(s, &edit, get(r, "start"), &first) ||
            !text_position(s, &edit, get(r, "end"), &last) || last < first ||
            length > LSP_MAX_SOURCE - (edit.size - (last - first)))
        {
            return false;
        }
        size_t size = edit.size - (last - first) + length;
        char *result = mem_atomic(size + 1);
        if (!result)
        {
            return false;
        }
        memcpy(result, edit.text, first);
        memcpy(result + first, text, length);
        memcpy(result + first + length, edit.text + last, edit.size - last);
        if (!text_set(&edit, result, size))
        {
            return false;
        }
    }
    *doc = edit;
    doc->version = yyjson_get_sint(version);
    doc->used = ++s->clock;
    invalidate(s, doc, false);
    return true;
}

void document_close(Server *s, Document *doc)
{
    if (!doc || !doc->open)
    {
        return;
    }
    doc->open = false;
    publish_diagnostics(s, doc);
    doc->text = NULL;
    doc->analyzed = false;
    invalidate(s, doc, true);
    for (size_t i = 0; i < s->doc_count; ++i)
    {
        if (s->docs[i] == doc)
        {
            remove_document(s, i);
            break;
        }
    }
}

void document_touch(Server *s, const char *uri, bool deleted)
{
    if (!uri)
    {
        return;
    }
    const char *path = canonical(uri_path(uri));
    if (!path)
    {
        return;
    }
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    bool config = !strcmp(base, "atom.project");
    size_t n = strlen(base);
    if (!config && (n < 5 || strcmp(base + n - 5, ".atom")))
    {
        return;
    }
    Document *doc = document_find(s, uri);
    if (doc && doc->open)
    {
        return;
    }
    if (doc)
    {
        doc->analyzed = false;
        doc->text = NULL;
    }
    if (!deleted && !config && (doc || workspace_indexed(s, path)))
    {
        load(s, path);
    }
    invalidate(s, doc, deleted || !doc || config);
    if (deleted && doc)
    {
        for (size_t i = 0; i < s->doc_count; ++i)
        {
            if (s->docs[i] == doc)
            {
                remove_document(s, i);
                break;
            }
        }
    }
}

static bool match(const char *pattern, const char *path)
{
    const char *star = NULL, *retry = NULL;
    while (*path)
    {
        if (*pattern == '?' || *pattern == *path)
        {
            ++pattern;
            ++path;
        }
        else if (*pattern == '*')
        {
            star = ++pattern;
            retry = path;
        }
        else if (star)
        {
            pattern = star;
            path = ++retry;
        }
        else
        {
            return false;
        }
    }
    while (*pattern == '*')
    {
        ++pattern;
    }
    return !*pattern;
}

static bool excluded(Server *s, const char *name, const char *relative)
{
    static const char *const dirs[] = { "build",  "dist", "out",        "target",     "node_modules",
                                        "vendor", "deps", "CMakeFiles", "__pycache__" };
    if (*name == '.' || !strncmp(name, "build-", 6) || !strncmp(name, "cmake-build-", 12))
    {
        return true;
    }
    for (size_t i = 0; i < sizeof(dirs) / sizeof(*dirs); ++i)
    {
        if (!strcmp(name, dirs[i]))
        {
            return true;
        }
    }
    for (size_t i = 0; i < s->settings.exclusion_count; ++i)
    {
        const char *pattern = s->settings.exclusions[i];
        if (match(pattern, name) || match(pattern, relative) ||
            (!strncmp(pattern, "**/", 3) && match(pattern + 3, relative)))
        {
            return true;
        }
    }
    return false;
}

bool workspace_indexed(Server *s, const char *path)
{
    if (!s->settings.indexing || !s->index || !path)
    {
        return false;
    }
    for (size_t i = 0; i < s->index->root_count; ++i)
    {
        const char *root = s->index->roots[i];
        if (!beneath(path, root))
        {
            continue;
        }
        const char *relative = path + strlen(root);
        if (*relative == '/')
        {
            ++relative;
        }
        bool included = *relative != 0;
        for (const char *part = relative; included && *part;)
        {
            const char *next = strchr(part, '/');
            if (!next)
            {
                included = !excluded(s, part, relative);
            }
            else
            {
                const char *name = mem_text(part, (size_t)(next - part));
                const char *prefix = mem_text(relative, (size_t)(next - relative));
                included = name && prefix && !excluded(s, name, prefix);
            }
            if (!next)
            {
                break;
            }
            part = next + 1;
        }
        if (included)
        {
            return true;
        }
    }
    return false;
}

static void close_directory(Index *idx)
{
    if (!idx->dir)
    {
        return;
    }
    uv_fs_t req;
    uv_fs_closedir(NULL, &req, idx->dir, NULL);
    uv_fs_req_cleanup(&req);
    idx->dir = NULL;
}

static void restart_index(Server *s)
{
    Index *idx = s->index;
    close_directory(idx);
    idx->head = idx->tail = idx->files = 0;
    memset(idx->todo, 0, sizeof(idx->todo));
    if (s->settings.indexing)
    {
        for (size_t i = 0; i < idx->root_count; ++i)
        {
            idx->todo[idx->tail++] = (Directory){ idx->roots[i], "", 0 };
        }
    }
}

void workspace_folders(Server *s, Json *added, Json *removed, const char *fallback)
{
    Index *idx = s->index;
    if (!idx)
    {
        return;
    }
    size_t i, n;
    Json *item;
    yyjson_arr_foreach(removed, i, n, item)
    {
        const char *path = canonical(uri_path(field(item, "uri")));
        for (size_t j = 0; j < idx->root_count; ++j)
        {
            if (equals_path(path, idx->roots[j]))
            {
                idx->roots[j] = idx->roots[--idx->root_count];
                break;
            }
        }
    }
    yyjson_arr_foreach(added, i, n, item)
    {
        const char *path = canonical(uri_path(field(item, "uri")));
        bool duplicate = false;
        for (size_t j = 0; j < idx->root_count; ++j)
        {
            duplicate |= equals_path(path, idx->roots[j]);
        }
        if (path && !duplicate && idx->root_count < ROOT_LIMIT)
        {
            idx->roots[idx->root_count++] = path;
        }
    }
    if (!idx->root_count && fallback)
    {
        const char *path = canonical(uri_path(fallback));
        if (path)
        {
            idx->roots[idx->root_count++] = path;
        }
    }
    restart_index(s);
    invalidate(s, NULL, true);
}

static bool setting(Json *root, const char *key, bool fallback)
{
    Json *v = get(root, key);
    return yyjson_is_bool(v) ? yyjson_get_bool(v) : fallback;
}

static const char **strings(Json *list, size_t *count)
{
    *count = 0;
    size_t size = yyjson_arr_size(list);
    if (!size)
    {
        return NULL;
    }
    if (size > 128)
    {
        size = 128;
    }
    const char **out = mem_alloc(size * sizeof(*out));
    if (!out)
    {
        return NULL;
    }
    for (size_t i = 0; i < size; ++i)
    {
        const char *value = str(yyjson_arr_get(list, i));
        if (value && *value && strlen(value) <= 4096)
        {
            const char *copy = mem_text(value, strlen(value));
            if (copy)
            {
                out[(*count)++] = copy;
            }
        }
    }
    return out;
}

void workspace_settings(Server *s, Json *root)
{
    if (!s->index)
    {
        s->index = mem_alloc(sizeof(*s->index));
    }
    if (!s->index)
    {
        return;
    }
    if (get(root, "atom"))
    {
        root = get(root, "atom");
    }
    Json *warnings = get(root, "warnings"), *hints = get(root, "inlayHints");
    Json *index = get(root, "indexing");
    Settings settings = { .diagnostics = setting(root, "diagnostics", true),
                          .unused_locals = setting(warnings, "unusedLocals", false),
                          .unused_imports = setting(warnings, "unusedImports", true),
                          .shadow = setting(warnings, "shadowing", false),
                          .unreachable = setting(warnings, "unreachableCode", true),
                          .suspicious = setting(warnings, "suspiciousExpressions", false),
                          .operations = setting(warnings, "invalidOperations", false),
                          .parameter_hints = setting(hints, "parameterNames", false),
                          .value_hints = setting(hints, "inferredValues", false),
                          .return_hints = setting(hints, "functionReturns", false),
                          .packed_hints = setting(hints, "packedFields", false),
                          .indexing = setting(index, "enabled", true),
                          .logging = setting(root, "serverLogging", false) };
    uint64_t width = yyjson_get_uint(get(get(root, "formatting"), "indentWidth"));
    settings.indent = width >= 1 && width <= 16 ? (unsigned)width : 0;
    settings.exclusions = strings(get(index, "exclude"), &settings.exclusion_count);
    settings.module_paths = strings(get(root, "modulePaths"), &settings.module_path_count);
    bool reindex =
        settings.indexing != s->settings.indexing || settings.exclusion_count != s->settings.exclusion_count;
    for (size_t i = 0; i < settings.exclusion_count && !reindex; ++i)
    {
        reindex = strcmp(settings.exclusions[i], s->settings.exclusions[i]) != 0;
    }
    s->settings = settings;
    if (reindex)
    {
        restart_index(s);
    }
    invalidate(s, NULL, true);
}

bool workspace_pending(Server *s)
{
    for (size_t i = 0; i < s->doc_count; ++i)
    {
        if (s->docs[i]->open && s->docs[i]->dirty)
        {
            return true;
        }
    }
    Index *idx = s->index;
    return s->ready && idx && (idx->dir || idx->head < idx->tail) && idx->files < INDEX_FILE_LIMIT;
}

void workspace_step(Server *s)
{
    for (size_t i = 0; i < s->doc_count; ++i)
    {
        if (s->docs[i]->open && s->docs[i]->dirty)
        {
            s->docs[i]->dirty = false;
            publish_diagnostics(s, s->docs[i]);
            return;
        }
    }
    Index *idx = s->index;
    if (!idx || idx->files >= INDEX_FILE_LIMIT)
    {
        return;
    }
    uv_fs_t req;
    if (!idx->dir)
    {
        if (idx->head == idx->tail)
        {
            return;
        }
        idx->current = idx->todo[idx->head++];
        if (uv_fs_opendir(NULL, &req, idx->current.path, NULL) == 0)
        {
            idx->dir = req.ptr;
        }
        uv_fs_req_cleanup(&req);
        return;
    }
    uv_dirent_t entry;
    idx->dir->dirents = &entry;
    idx->dir->nentries = 1;
    int result = uv_fs_readdir(NULL, &req, idx->dir, NULL);
    if (result > 0)
    {
        const char *relative = join(idx->current.relative, entry.name);
        if (relative && !excluded(s, entry.name, relative))
        {
            const char *path = join(idx->current.path, entry.name);
            if (path && entry.type == UV_DIRENT_DIR && idx->tail < DIR_LIMIT && idx->current.depth < 24)
            {
                idx->todo[idx->tail++] = (Directory){ path, relative, idx->current.depth + 1 };
            }
            size_t length = strlen(entry.name);
            if (path && entry.type == UV_DIRENT_FILE && length >= 5 &&
                !strcmp(entry.name + length - 5, ".atom"))
            {
                ++idx->files;
                Document *doc = load(s, path);
                if (doc && doc->size <= 32768)
                {
                    analyze(s, doc);
                }
            }
        }
    }
    uv_fs_req_cleanup(&req);
    if (result <= 0 || idx->files >= INDEX_FILE_LIMIT)
    {
        close_directory(idx);
    }
}

void workspace_free(Server *s)
{
    if (s->index)
    {
        close_directory(s->index);
    }
}

static const char *project_file(Server *s, Document *doc)
{
    const char *root = NULL;
    for (size_t i = 0; i < s->index->root_count; ++i)
    {
        if (beneath(doc->path, s->index->roots[i]) && (!root || strlen(s->index->roots[i]) > strlen(root)))
        {
            root = s->index->roots[i];
        }
    }
    const char *dir = parent(doc->path);
    for (unsigned depth = 0; dir && depth < 32; ++depth)
    {
        const char *file = join(dir, "atom.project");
        if (regular(file, 65536))
        {
            return file;
        }
        if (root && equals_path(dir, root))
        {
            break;
        }
        uv_stat_t git;
        if (!root && stat_path(join(dir, ".git"), &git))
        {
            break;
        }
        dir = parent(dir);
    }
    return NULL;
}

static bool module_load(void *context, const char *importer, const char *name, AtomSource *source)
{
    Server *s = context;
    char *candidate = atom_module_candidate(importer, name);
    if (!candidate)
    {
        return false;
    }
    // Canonicalize even when the document exists only in the editor, by
    // resolving its parent directory when the final component is absent.
    const char *path = canonical(mem_text(candidate, strlen(candidate)));
    free(candidate);
    if (!path)
    {
        return false;
    }
    Document *doc = load(s, path);
    if (!doc)
    {
        const char *base = strrchr(path, '/');
        const char *dir = parent(path);
        if (base && dir)
        {
            doc = load(s, join(canonical(dir), base + 1));
        }
    }
    if (!doc)
    {
        return false;
    }
    *source = (AtomSource){ doc->path, doc->text, doc->size };
    return true;
}

typedef struct
{
    AtomModulePaths paths;
    const char *directories[128];
    size_t explicit_count;
    bool allocated;
} SearchPaths;

static void search_paths(Server *s, Document *doc, SearchPaths *search)
{
    const char *file = project_file(s, doc);
    const char *dir = parent(file ? file : doc->path);
    size_t count = 0;
    for (size_t i = 0; i < s->settings.module_path_count && count < 128; ++i)
    {
        const char *p = s->settings.module_paths[i];
        const char *path = *p == '/' || *p == '\\' || p[1] == ':' || !dir ? p : join(dir, p);
        if (path)
        {
            search->directories[count++] = path;
        }
    }
    search->paths = (AtomModulePaths){ count, search->directories };
    search->allocated = file && project_load(file, &search->paths, &search->explicit_count);
}

static bool explicit_path(const char *name)
{
    return *name == '/' || *name == '\\' || (*name && name[1] == ':') || !strncmp(name, "./", 2) ||
           !strncmp(name, "../", 3) || !strncmp(name, ".\\", 2) || !strncmp(name, "..\\", 3);
}

Document *module_document(Server *s, Document *doc, Node *import)
{
    const char *name = atom_text(import->value);
    if (!doc->path || !name || !import->flag || s->load_depth >= 16)
    {
        return NULL;
    }
    Symbol *binding = symbol_for(doc, import->binding);
    if (binding && binding->import_epoch == s->topology && binding->imported && binding->imported->text)
    {
        analyze(s, binding->imported);
        return binding->imported;
    }
    AtomSource source;
    bool found = module_load(s, doc->path, name, &source);
    if (!found && *name && !explicit_path(name))
    {
        SearchPaths search = { 0 };
        search_paths(s, doc, &search);
        AtomModulePaths paths = search.paths;
        if (paths.count > 128)
        {
            paths.count = 128;
        }
        found = atom_module_search(&paths, doc->path, name, module_load, s, &source);
        if (search.allocated)
        {
            project_free(&search.paths, search.explicit_count);
        }
    }
    if (!found)
    {
        return NULL;
    }
    Document *target = find_path(s, source.filename);
    if (binding)
    {
        binding->imported = target;
        binding->import_epoch = s->topology;
    }
    if (!target || target == doc)
    {
        return target;
    }
    size_t i = 0;
    while (i < doc->dependency_count && doc->dependencies[i] != target)
    {
        ++i;
    }
    if (i == doc->dependency_count && i < 256 &&
        mem_grow((void **)&doc->dependencies, &doc->dependency_capacity, i + 1, sizeof(Document *), false))
    {
        doc->dependencies[doc->dependency_count++] = target;
    }
    ++s->load_depth;
    analyze(s, target);
    --s->load_depth;
    return target;
}

static bool path_listed(Value *items, const char *name)
{
    size_t i, n;
    Value *item;
    yyjson_mut_arr_foreach(items, i, n, item)
    {
        const char *label = yyjson_mut_get_str(yyjson_mut_obj_get(item, "label"));
        if (label && !strcmp(label, name))
        {
            return true;
        }
    }
    return false;
}

static void complete_directory(Request *req, Value *out, const char *dir, const char *typed, size_t start)
{
    if (!dir)
    {
        return;
    }
    uv_fs_t scan;
    int count = uv_fs_scandir(NULL, &scan, dir, 0, NULL);
    uv_dirent_t entry;
    for (size_t i = 0;
         count > 0 && i < 2000 && yyjson_mut_arr_size(out) < 100 && uv_fs_scandir_next(&scan, &entry) == 0;
         ++i)
    {
        size_t length = strlen(entry.name);
        bool directory = entry.type == UV_DIRENT_DIR;
        if (*entry.name == '.' || strncmp(entry.name, typed, strlen(typed)) ||
            (!directory && (length < 5 || strcmp(entry.name + length - 5, ".atom"))) ||
            path_listed(out, entry.name))
        {
            continue;
        }
        Buffer insertion = { 0 };
        bool ok = true;
        for (const char *p = entry.name; *p && ok; ++p)
        {
            if (*p == '\\' || *p == '\'' || *p == '{')
            {
                ok = buf_write(&insertion, "\\", 1);
            }
            if (ok)
            {
                ok = buf_write(&insertion, p, 1);
            }
        }
        if (ok && directory)
        {
            ok = buf_write(&insertion, "/", 1);
        }
        if (!ok)
        {
            continue;
        }
        Value *item = object(req->reply), *edit = object(req->reply);
        string(item, req->reply, "label", entry.name);
        integer(item, req->reply, "kind", directory ? 19 : 17);
        put(edit, req->reply, "range", range(req->reply, req->server, req->doc, start, req->offset));
        string(edit, req->reply, "newText", insertion.data);
        put(item, req->reply, "textEdit", edit);
        push(out, item);
    }
    uv_fs_req_cleanup(&scan);
}

Value *path_completion(Request *req, const char *prefix, size_t start)
{
    Value *out = array(req->reply);
    if (!prefix || !req->doc->path)
    {
        return out;
    }
    const char *slash = strrchr(prefix, '/');
    size_t dir_length = slash ? (size_t)(slash + 1 - prefix) : 0;
    const char *dir = mem_text(prefix, dir_length);
    if (!dir)
    {
        return out;
    }
    char *candidate = atom_module_candidate(req->doc->path, dir);
    complete_directory(req, out, candidate, prefix + dir_length, start + dir_length);
    free(candidate);
    if (!explicit_path(prefix))
    {
        SearchPaths search = { 0 };
        search_paths(req->server, req->doc, &search);
        for (size_t i = 0; i < search.paths.count && i < 128 && yyjson_mut_arr_size(out) < 100 &&
                           !cancelled(req->server, req->id);
             ++i)
        {
            complete_directory(
                req, out, join(search.paths.directories[i], dir), prefix + dir_length, start + dir_length);
        }
        if (search.allocated)
        {
            project_free(&search.paths, search.explicit_count);
        }
    }
    return out;
}

bool workspace_index_complete(Server *s)
{
    Index *idx = s->index;
    return s->settings.indexing && idx->root_count && !idx->dir && idx->head == idx->tail &&
           idx->tail < DIR_LIMIT && idx->files < LSP_MAX_DOCUMENTS && s->doc_count < LSP_MAX_DOCUMENTS;
}

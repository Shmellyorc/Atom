#include "lsp.h"
#include "atom_native.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <signal.h>
#endif

#define TOOLING_API 1

static Value *string_list(Reply *r, const char *const *strings, size_t count)
{
    Value *out = array(r);
    for (size_t i = 0; i < count; ++i)
    {
        push(out, yyjson_mut_strcpy(r, strings[i]));
    }
    return out;
}

static Value *provider(Reply *r, Value *caps, const char *name)
{
    Value *value = object(r);
    put(caps, r, name, value);
    return value;
}

static void triggers(Reply *r, Value *caps, const char *provider_name, const char *const *items, size_t count)
{
    put(provider(r, caps, provider_name), r, "triggerCharacters", string_list(r, items, count));
}

static Value *initialize(Request *req)
{
    Server *s = req->server;
    Json *caps = get(req->params, "capabilities"), *td = get(caps, "textDocument");
    Json *encoding = get(get(caps, "general"), "positionEncodings");
    size_t i, n;
    Json *item;
    yyjson_arr_foreach(encoding, i, n, item)
    {
        const char *name = str(item);
        if (name && !strcmp(name, "utf-8"))
        {
            s->utf8 = true;
            break;
        }
        if (name && !strcmp(name, "utf-16"))
        {
            break;
        }
    }
    Json *completion = get(get(td, "completion"), "completionItem");
    Json *diagnostic = get(td, "publishDiagnostics"), *workspace = get(caps, "workspace");
    s->snippets = yyjson_get_bool(get(completion, "snippetSupport"));
    s->versioned_diagnostics = yyjson_get_bool(get(diagnostic, "versionSupport"));
    s->related_diagnostics = yyjson_get_bool(get(diagnostic, "relatedInformation"));
    s->diagnostic_tags = yyjson_is_obj(get(diagnostic, "tagSupport"));
    s->hierarchical_symbols =
        yyjson_get_bool(get(get(td, "documentSymbol"), "hierarchicalDocumentSymbolSupport"));
    s->document_changes = yyjson_get_bool(get(get(workspace, "workspaceEdit"), "documentChanges"));
    s->prepare_rename = yyjson_get_bool(get(get(td, "rename"), "prepareSupport"));
    s->configure_request = yyjson_get_bool(get(workspace, "configuration"));
    s->watch_request = yyjson_get_bool(get(get(workspace, "didChangeWatchedFiles"), "dynamicRegistration"));
    const char *root = field(req->params, "rootUri");
    if (!root)
    {
        const char *path = field(req->params, "rootPath");
        if (path && *path)
        {
            root = path_uri(path);
        }
    }
    workspace_settings(s, get(req->params, "initializationOptions"));
    workspace_folders(s, get(req->params, "workspaceFolders"), NULL, root);

    Reply *r = req->reply;
    Value *result = object(r), *info = object(r), *server = object(r);
    string(info, r, "name", "atomls");
    string(info, r, "version", ATOM_VERSION);
    put(result, r, "serverInfo", info);
    put(result, r, "capabilities", server);
    string(server, r, "positionEncoding", s->utf8 ? "utf-8" : "utf-16");
    Value *sync = provider(r, server, "textDocumentSync");
    put_bool(sync, r, "openClose", true);
    integer(sync, r, "change", 2);
    put_bool(sync, r, "save", true);
    static const char *const completions[] = { ".", "'", "/" }, *const signatures[] = { "(", "," };
    triggers(r, server, "completionProvider", completions, sizeof(completions) / sizeof(*completions));
    triggers(r, server, "signatureHelpProvider", signatures, sizeof(signatures) / sizeof(*signatures));
    static const char *const simple[] = {
        "hoverProvider",           "definitionProvider",         "declarationProvider",
        "referencesProvider",      "documentHighlightProvider",  "documentSymbolProvider",
        "workspaceSymbolProvider", "documentFormattingProvider", "documentRangeFormattingProvider",
        "foldingRangeProvider",    "selectionRangeProvider",     "inlayHintProvider"
    };
    for (size_t j = 0; j < sizeof(simple) / sizeof(*simple); ++j)
    {
        put_bool(server, r, simple[j], true);
    }
    if (s->prepare_rename)
    {
        put_bool(provider(r, server, "renameProvider"), r, "prepareProvider", true);
    }
    else
    {
        put_bool(server, r, "renameProvider", true);
    }
    const char *const actions[] = { "quickfix", "source.fixAll" };
    put(provider(r, server, "codeActionProvider"), r, "codeActionKinds", string_list(r, actions, 2));
    static const char *const types[] = { "keyword",    "function",  "method",   "parameter",      "variable",
                                         "enumMember", "namespace", "property", "type",           "string",
                                         "number",     "operator",  "comment",  "nativeFunction", "character" };
    Value *semantic = provider(r, server, "semanticTokensProvider");
    Value *legend = provider(r, semantic, "legend");
    put(legend, r, "tokenTypes", string_list(r, types, s->custom_tokens ? 15 : 13));
    put(legend, r, "tokenModifiers", array(r));
    put_bool(semantic, r, "full", true);
    Value *ws = provider(r, server, "workspace");
    Value *folders = provider(r, ws, "workspaceFolders");
    put_bool(folders, r, "supported", true);
    put_bool(folders, r, "changeNotifications", true);
    Json *file_client = get(workspace, "fileOperations");
    const char *const events[] = { "didCreate", "didRename", "didDelete" };
    Value *ops = NULL;
    for (size_t j = 0; j < sizeof(events) / sizeof(*events); ++j)
    {
        if (!yyjson_get_bool(get(file_client, events[j])))
        {
            continue;
        }
        if (!ops)
        {
            ops = provider(r, ws, "fileOperations");
        }
        Value *filters = array(r);
        const char *const patterns[] = { "**/*.atom", "**/atom.project" };
        for (size_t k = 0; k < sizeof(patterns) / sizeof(*patterns); ++k)
        {
            Value *filter = object(r), *pattern = object(r);
            string(filter, r, "scheme", "file");
            string(pattern, r, "glob", patterns[k]);
            string(pattern, r, "matches", "file");
            put(filter, r, "pattern", pattern);
            push(filters, filter);
        }
        put(provider(r, ops, events[j]), r, "filters", filters);
    }
    return result;
}

static void send_request(Server *s, Reply *r, const char *id, const char *method, Value *params)
{
    Value *root = object(r);
    string(root, r, "jsonrpc", "2.0");
    string(root, r, "id", id);
    string(root, r, "method", method);
    put(root, r, "params", params);
    yyjson_mut_doc_set_root(r, root);
    if (!write_response(r))
    {
        s->output_failed = true;
    }
}

static void request_configuration(Server *s)
{
    Reply *r = yyjson_mut_doc_new(NULL);
    if (!r)
    {
        return;
    }
    Value *params = object(r), *items = array(r), *item = object(r);
    string(item, r, "section", "atom");
    push(items, item);
    put(params, r, "items", items);
    send_request(s, r, "atomls/configuration", "workspace/configuration", params);
    yyjson_mut_doc_free(r);
}

static void register_watcher(Server *s)
{
    Reply *r = yyjson_mut_doc_new(NULL);
    if (!r)
    {
        return;
    }
    Value *params = object(r), *registrations = array(r), *item = object(r);
    string(item, r, "id", "atomls/files");
    string(item, r, "method", "workspace/didChangeWatchedFiles");
    Value *opts = object(r), *watchers = array(r);
    const char *const patterns[] = { "**/*.atom", "**/atom.project" };
    for (size_t i = 0; i < 2; ++i)
    {
        Value *watch = object(r);
        string(watch, r, "globPattern", patterns[i]);
        push(watchers, watch);
    }
    put(opts, r, "watchers", watchers);
    put(item, r, "registerOptions", opts);
    push(registrations, item);
    put(params, r, "registrations", registrations);
    send_request(s, r, "atomls/registerWatcher", "client/registerCapability", params);
    yyjson_mut_doc_free(r);
}

static void log_count(Server *s, const char *format, size_t count)
{
    Reply *r = yyjson_mut_doc_new(NULL);
    if (r)
    {
        char message[96];
        snprintf(message, sizeof(message), format, count);
        Value *params = object(r);
        integer(params, r, "type", 3); // LSP MessageType.Info
        string(params, r, "message", message);
        notify(s, "window/logMessage", r, params);
        yyjson_mut_doc_free(r);
    }
}

static void receive_notification(Server *s, const char *method, Json *params)
{
    if (!strcmp(method, "initialized") && s->initialized && !s->shutdown && !s->ready)
    {
        s->ready = true;
        if (s->configure_request)
        {
            request_configuration(s);
        }
        if (s->watch_request)
        {
            register_watcher(s);
        }
        return;
    }
    if (!s->ready || s->shutdown)
    {
        return;
    }
    Json *td = get(params, "textDocument");
    const char *uri = field(td, "uri");
    if (!strcmp(method, "textDocument/didOpen"))
    {
        document_open(s, uri, td);
    }
    else if (!strcmp(method, "textDocument/didChange"))
    {
        document_change(s, document_find(s, uri), get(params, "contentChanges"), get(td, "version"));
    }
    else if (!strcmp(method, "textDocument/didClose"))
    {
        document_close(s, document_find(s, uri));
    }
    else if (!strcmp(method, "textDocument/didSave"))
    {
        Document *doc = document_find(s, uri);
        if (doc && doc->open)
        {
            doc->dirty = true;
        }
    }
    else if (!strcmp(method, "workspace/didChangeConfiguration"))
    {
        Json *settings = get(params, "settings");
        if (yyjson_is_obj(settings))
        {
            workspace_settings(s, settings);
        }
        else if (s->configure_request)
        {
            request_configuration(s);
        }
    }
    else if (!strcmp(method, "workspace/didChangeWorkspaceFolders"))
    {
        Json *event = get(params, "event");
        workspace_folders(s, get(event, "added"), get(event, "removed"), NULL);
    }
    else if (!strcmp(method, "workspace/didChangeWatchedFiles"))
    {
        size_t i, n;
        Json *change;
        yyjson_arr_foreach(get(params, "changes"), i, n, change)
            document_touch(s, field(change, "uri"), yyjson_get_int(get(change, "type")) == 3);
    }
    else if (!strcmp(method, "workspace/didCreateFiles") || !strcmp(method, "workspace/didDeleteFiles") ||
             !strcmp(method, "workspace/didRenameFiles"))
    {
        size_t i, n;
        Json *file;
        yyjson_arr_foreach(get(params, "files"), i, n, file)
        {
            if (!strcmp(method, "workspace/didRenameFiles"))
            {
                document_touch(s, field(file, "oldUri"), true);
                document_touch(s, field(file, "newUri"), false);
            }
            else
            {
                document_touch(s, field(file, "uri"), !strcmp(method, "workspace/didDeleteFiles"));
            }
        }
    }
}

static Value *fail(Request *req, int code, const char *message)
{
    req->error_code = code;
    req->error = message;
    return NULL;
}

static Value *dispatch(Request *req, const char *method)
{
    Server *s = req->server;
    if (s->shutdown)
    {
        return fail(req, -32600, "AtomLS has shut down.");
    }
    if (!strcmp(method, "initialize"))
    {
        if (s->initialized)
        {
            return fail(req, -32600, "AtomLS is already initialized.");
        }
        if (!yyjson_is_obj(req->params))
        {
            return fail(req, -32602, "Expected initialization parameters.");
        }
        Json *types =
            get(get(get(get(req->params, "capabilities"), "textDocument"), "semanticTokens"), "tokenTypes");
        size_t i, n;
        Json *type;
        yyjson_arr_foreach(types, i, n, type)
        {
            const char *name = str(type);
            if (name && !strcmp(name, "nativeFunction"))
            {
                s->custom_tokens = true;
            }
        }
        if (yyjson_get_bool(get(get(req->params, "initializationOptions"), "atomSemanticTypes")))
        {
            s->custom_tokens = true;
        }
        s->initialized = true;
        return initialize(req);
    }
    if (!s->initialized)
    {
        return fail(req, -32002, "AtomLS is waiting for initialization.");
    }
    if (!strcmp(method, "shutdown"))
    {
        s->shutdown = true;
        return NULL;
    }
    if (!strcmp(method, "workspace/symbol"))
    {
        return workspace_symbols(req);
    }
    if (strncmp(method, "textDocument/", 13))
    {
        return fail(req, -32601, "Method not found.");
    }
    const char *feature = method + 13;
    bool point =
        !strcmp(feature, "completion") || !strcmp(feature, "hover") || !strcmp(feature, "signatureHelp");
    static const char *const nav[] = { "definition",        "declaration",   "references",
                                       "documentHighlight", "prepareRename", "rename" };
    bool navigate = false;
    for (size_t i = 0; i < sizeof(nav) / sizeof(*nav); ++i)
    {
        navigate |= !strcmp(feature, nav[i]);
    }
    const char *uri = field(get(req->params, "textDocument"), "uri");
    if (!uri)
    {
        return fail(req, -32602, "Expected a text document URI.");
    }
    req->doc = document_load(s, uri);
    if (!req->doc)
    {
        return NULL;
    }
    analyze(s, req->doc);
    if ((point || navigate) && !text_position(s, req->doc, get(req->params, "position"), &req->offset))
    {
        return fail(req, -32602, "Invalid text document position.");
    }
    if (navigate)
    {
        return navigation(req, feature);
    }
    if (!strcmp(feature, "completion"))
    {
        Value *result = completion(req);
        if (s->settings.logging)
        {
            Value *items = yyjson_mut_is_obj(result) ? yyjson_mut_obj_get(result, "items") : result;
            log_count(s, "AtomLS completion returned %zu items.", yyjson_mut_arr_size(items));
        }
        return result;
    }
    if (!strcmp(feature, "hover"))
    {
        return hover(req);
    }
    if (!strcmp(feature, "signatureHelp"))
    {
        return signature_help(req);
    }
    if (!strcmp(feature, "documentSymbol"))
    {
        return document_symbols(req);
    }
    if (!strcmp(feature, "formatting"))
    {
        return formatting(req, false);
    }
    if (!strcmp(feature, "rangeFormatting"))
    {
        return formatting(req, true);
    }
    if (!strcmp(feature, "semanticTokens/full"))
    {
        return semantic_tokens(req);
    }
    if (!strcmp(feature, "foldingRange"))
    {
        return folding_ranges(req);
    }
    if (!strcmp(feature, "selectionRange"))
    {
        return selection_ranges(req);
    }
    if (!strcmp(feature, "inlayHint"))
    {
        return inlay_hints(req);
    }
    if (!strcmp(feature, "codeAction"))
    {
        return code_actions(req);
    }
    return fail(req, -32601, "Method not found.");
}

static void respond(Request *req, Value *result)
{
    Reply *r = req->reply;
    Value *root = object(r);
    string(root, r, "jsonrpc", "2.0");
    put(root, r, "id", req->id ? yyjson_val_mut_copy(r, req->id) : yyjson_mut_null(r));
    if (req->error)
    {
        Value *error = provider(r, root, "error");
        integer(error, r, "code", req->error_code);
        string(error, r, "message", req->error);
    }
    else
    {
        put(root, r, "result", result ? result : yyjson_mut_null(r));
    }
    yyjson_mut_doc_set_root(r, root);
    if (!write_response(r))
    {
        req->server->output_failed = true;
    }
}

static bool process(Server *s, Json *root, bool invalid)
{
    const char *method = field(root, "method"), *version = field(root, "jsonrpc");
    Json *id = get(root, "id"), *params = get(root, "params");
    bool valid = version && !strcmp(version, "2.0") &&
                 (!id || yyjson_is_str(id) || yyjson_is_int(id) || yyjson_is_null(id));
    if (valid && !method && id && (get(root, "result") || get(root, "error")))
    {
        const char *which = str(id);
        if (which && !strcmp(which, "atomls/configuration") && !s->shutdown)
        {
            Json *settings = yyjson_arr_get(get(root, "result"), 0);
            if (yyjson_is_obj(settings))
            {
                workspace_settings(s, settings);
            }
        }
        return true;
    }
    if (valid && method && !id)
    {
        if (!strcmp(method, "exit"))
        {
            return false;
        }
        receive_notification(s, method, params);
        return true;
    }
    Reply *reply = yyjson_mut_doc_new(NULL);
    if (!reply)
    {
        return false;
    }
    Request req = { .server = s, .reply = reply, .id = valid ? id : NULL, .params = params };
    Value *result = NULL;
    if (invalid)
    {
        fail(&req, -32700, "Invalid JSON-RPC message.");
    }
    else if (!valid || !method)
    {
        fail(&req, -32600, "Invalid JSON-RPC request.");
    }
    else if (cancelled(s, id))
    {
        fail(&req, -32800, "Request cancelled.");
    }
    else
    {
        result = dispatch(&req, method);
        if (!req.error && strcmp(method, "initialize") && strcmp(method, "shutdown") && cancelled(s, id))
        {
            fail(&req, -32800, "Request cancelled.");
        }
        else if (!req.error &&
                 (strstr(method, "Formatting") || strstr(method, "formatting") ||
                  !strcmp(method, "textDocument/rename") || !strcmp(method, "textDocument/codeAction")) &&
                 newer_edits(s, req.doc))
        {
            fail(&req, -32801, "The Atom document changed.");
        }
    }
    respond(&req, result);
    yyjson_mut_doc_free(reply);
    return !s->output_failed;
}

static int atomls_main(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "version")))
    {
        printf("atomls %s (tooling API %d)\n", ATOM_VERSION, TOOLING_API);
        return 0;
    }
    if (argc > 1 && (argc != 2 || strcmp(argv[1], "--stdio")))
    {
        fputs("Usage: atomls [--stdio | --version]\n", stderr);
        return 2;
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    mem_init();
    Server s = { 0 };
    if (!input_start(&s))
    {
        return 1;
    }
    for (;;)
    {
        bool closed, invalid, pending = s.ready && !s.shutdown && workspace_pending(&s);
        yyjson_doc *frame = input_next(&s, pending, &closed, &invalid);
        if (closed)
        {
            break;
        }
        if (frame || invalid)
        {
            bool keep = process(&s, yyjson_doc_get_root(frame), invalid);
            yyjson_doc_free(frame);
            if (!keep)
            {
                break;
            }
        }
        else if (pending)
        {
            workspace_step(&s);
        }
        if (s.output_failed)
        {
            break;
        }
    }
    workspace_free(&s);
    input_stop(&s);
    return s.shutdown ? 0 : 1;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    (void)argc;
    (void)argv;
    return atom_windows_main(atomls_main);
#else
    return atomls_main(argc, argv);
#endif
}

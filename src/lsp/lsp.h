#ifndef ATOM_LSP_H
#define ATOM_LSP_H

#include "compiler/compiler.h"
#include <yyjson.h>

#define LSP_MAX_SOURCE (2u * 1024u * 1024u)
#define LSP_MAX_DOCUMENTS 512
#define LSP_MAX_ISSUES 100
#define LSP_INFERENCE_DEPTH 32

typedef yyjson_val Json;
typedef yyjson_mut_val Value;
typedef yyjson_mut_doc Reply;

typedef struct Document Document;
typedef struct Server Server;
typedef struct Index Index;
typedef struct Input Input;
typedef struct InferenceCall InferenceCall;

typedef struct
{
    const char *message, *code;
    Location loc;
    unsigned severity;
    const Node *related;
} Issue;

typedef struct
{
    const char *name;
    Node *key, *value;
    size_t offset;
} MemberWrite;

typedef struct
{
    Binding *binding;
    Node *decl, *value, *import, *receiver;
    Document *imported;
    const char *native_type;
    Node *alternatives[3];
    MemberWrite *writes;
    size_t write_count, write_capacity;
    unsigned alternative_count;
    uint64_t import_epoch;
    bool exported, parameter, ambiguous, unknown_assignment;
    unsigned reads;
} Symbol;

typedef struct
{
    Node *node;
    Scope *scope;
    size_t start, end;
    bool write;
} Occurrence;

typedef struct
{
    Scope *scope;
    Node *function;
    size_t start, end;
} Region;

typedef struct
{
    Node *receiver, *call;
    Scope *scope;
    const char *name;
} NativeBinding;

struct Document
{
    const char *uri, *path, *text;
    size_t size, line_count, *lines;
    unsigned char *wide_lines;
    bool open, analyzed, syntax_error, dirty, loading;
    int64_t version;
    uint64_t used, changed;
    Tokens tokens;
    Scope *scope;
    Node *tree;
    Issue *issues;
    size_t issue_count, issue_capacity, syntax_count;
    Symbol *symbols;
    size_t symbol_count, symbol_capacity;
    Occurrence *occurrences;
    size_t occurrence_count, occurrence_capacity;
    Region *regions;
    size_t region_count, region_capacity;
    NativeBinding *natives;
    size_t native_count, native_capacity;
    Document **dependencies;
    size_t dependency_count, dependency_capacity;
};

typedef struct
{
    bool diagnostics, unused_locals, unused_imports, shadow, unreachable, suspicious, operations;
    bool parameter_hints, value_hints, return_hints, packed_hints, indexing, logging;
    unsigned indent;
    const char **exclusions, **module_paths;
    size_t exclusion_count, module_path_count;
} Settings;

struct Server
{
    AtomVM vm;
    Settings settings;
    Index *index;
    Input *input;
    Document **docs;
    size_t doc_count, doc_capacity;
    uint64_t clock, topology;
    unsigned load_depth, inference_count;
    Binding *inference_bindings[LSP_INFERENCE_DEPTH];
    const InferenceCall *inference_call;
    bool utf8, snippets, versioned_diagnostics, related_diagnostics, hierarchical_symbols;
    bool document_changes, prepare_rename, diagnostic_tags, initialized, ready, shutdown, output_failed;
    bool configure_request, watch_request, custom_tokens;
};

typedef enum
{
    SH_UNKNOWN,
    SH_LITERAL,
    SH_DICT,
    SH_ARRAY,
    SH_LAYOUT,
    SH_PACKED,
    SH_PACKED_ARRAY,
    SH_FUNCTION,
    SH_MODULE,
    SH_NATIVE,
    SH_DESCRIPTOR,
    SH_UNION
} ShapeKind;

typedef struct
{
    const char *module, *name, *parameters, *result, *docs;
    bool enabled;
} Metadata;

typedef struct
{
    Document *doc;
    Scope *scope;
    Node *node;
} Expression;

typedef struct Shape Shape;
struct Shape
{
    ShapeKind kind;
    const char *type;
    Document *doc;
    Node *node;
    const Metadata *meta;
    const NativeBinding *native;
    Expression native_parameters, native_result;
    Binding *binding;
    const Symbol *dictionary;
    size_t dictionary_offset;
    const char *module;
    const Shape *return_hint;
    bool receiver, native_backed;
    unsigned variant_count;
    Shape *variants;
};

typedef struct
{
    const char *name;
    Shape shape;
    Document *doc;
    Node *decl;
    const char *origin;
    bool constant;
} Member;

typedef struct
{
    Server *server;
    Reply *reply;
    Document *doc;
    Json *params;
    Json *id;
    size_t offset;
    const char *error;
    int error_code;
} Request;

static inline Json *get(Json *object, const char *key)
{
    return yyjson_obj_get(object, key);
}
static inline const char *str(Json *value)
{
    const char *text = yyjson_get_str(value);
    return text && strlen(text) == yyjson_get_len(value) ? text : NULL;
}
static inline const char *field(Json *object, const char *key)
{
    return str(get(object, key));
}
static inline Value *object(Reply *r)
{
    return yyjson_mut_obj(r);
}
static inline Value *array(Reply *r)
{
    return yyjson_mut_arr(r);
}
static inline void put(Value *o, Reply *r, const char *key, Value *v)
{
    if (v)
    {
        yyjson_mut_obj_add_val(r, o, key, v);
    }
}
static inline void string(Value *o, Reply *r, const char *key, const char *v)
{
    if (v)
    {
        yyjson_mut_obj_add_strcpy(r, o, key, v);
    }
}
static inline void integer(Value *o, Reply *r, const char *key, int64_t v)
{
    yyjson_mut_obj_add_sint(r, o, key, v);
}
static inline void put_bool(Value *o, Reply *r, const char *key, bool v)
{
    yyjson_mut_obj_add_bool(r, o, key, v);
}
static inline void push(Value *a, Value *v)
{
    if (v)
    {
        yyjson_mut_arr_append(a, v);
    }
}

bool input_start(Server *s);
yyjson_doc *input_next(Server *s, bool background, bool *closed, bool *invalid);
bool cancelled(Server *s, Json *id);
bool newer_edits(Server *s, Document *doc);
void input_stop(Server *s);
bool write_response(Reply *reply);
void notify(Server *s, const char *method, Reply *reply, Value *params);

Document *document_find(Server *s, const char *uri);
Document *document_load(Server *s, const char *uri);
Document *document_open(Server *s, const char *uri, Json *item);
bool document_change(Server *s, Document *doc, Json *changes, Json *version);
void document_close(Server *s, Document *doc);
void document_touch(Server *s, const char *uri, bool deleted);
Document *module_document(Server *s, Document *doc, Node *import);
Value *path_completion(Request *req, const char *prefix, size_t start);
void workspace_folders(Server *s, Json *added, Json *removed, const char *fallback);
void workspace_settings(Server *s, Json *settings);
void workspace_step(Server *s);
bool workspace_pending(Server *s);
bool workspace_index_complete(Server *s);
bool workspace_indexed(Server *s, const char *path);
void workspace_free(Server *s);

bool text_set(Document *doc, const char *text, size_t size);
bool text_position(Server *s, Document *doc, Json *pos, size_t *offset);
size_t text_offset(Document *doc, Location loc);
size_t text_line(Document *doc, size_t offset);
Value *position(Reply *r, Server *s, Document *doc, size_t offset);
Value *range(Reply *r, Server *s, Document *doc, size_t start, size_t end);
size_t token_at(Document *doc, size_t offset);
size_t tokens_at(Document *doc, Tokens tokens, size_t offset);
size_t token_length(Token token);
const char *uri_path(const char *uri);
const char *path_uri(const char *path);
const char *atom_text(AtomValue value);

void analyze(Server *s, Document *doc);
void issue_add(
    Document *doc, Location loc, const char *message, const char *code, unsigned severity, const Node *related);
Symbol *symbol_for(Document *doc, Binding *binding);
Scope *scope_at(Document *doc, size_t offset);
Occurrence *occurrence_at(Document *doc, size_t offset);
bool interpolation_tokens(Server *s, Document *doc, size_t offset, Tokens *out);
Node *expression_before(Server *s, Document *doc, size_t before);
Shape infer(Server *s, Document *doc, Scope *scope, Node *node, unsigned depth);
Member member(Server *s, Shape shape, const char *name, unsigned depth);
size_t members(Server *s, Shape shape, Member *out, size_t max, unsigned depth);
size_t completion_members(Server *s, Shape shape, const char *prefix, size_t length, Member **out, size_t max);
const Metadata *metadata(const char *module, const char *name);
const Metadata *metadata_all(size_t *count);
bool module_known(const char *module);
bool module_available(const char *module);
bool metadata_available(const Metadata *entry);
const char *keyword_doc(TokenKind kind);
bool descriptor(const char *name);
const char *signature(Shape shape, const char *name, const char **labels, size_t *count);
const char *description(Shape shape, const char *name);

Member member_at(Request *req, Token token);
Token request_token(Request *req);
Shape function_return(Server *s, Shape fn);
void semantic_diagnostics(Server *s, Document *doc);

Value *completion(Request *req);
Value *hover(Request *req);
Value *signature_help(Request *req);
Value *inlay_hints(Request *req);
Value *navigation(Request *req, const char *method);
Value *document_symbols(Request *req);
Value *workspace_symbols(Request *req);
Value *formatting(Request *req, bool partial);
Value *semantic_tokens(Request *req);
Value *folding_ranges(Request *req);
Value *selection_ranges(Request *req);
Value *code_actions(Request *req);
Value *diagnostics(Server *s, Reply *r, Document *doc);
void publish_diagnostics(Server *s, Document *doc);

#endif

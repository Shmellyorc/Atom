#include "bytes.h"
#include <sqlite3.h>
#include <stdio.h>

typedef struct
{
    sqlite3 *handle;
    void *owner;
    unsigned transactions;
    uint64_t next_point;
} Database;

static AtomStatus error(AtomVM *vm, sqlite3 *handle, int code)
{
    const char *message = handle ? sqlite3_errmsg(handle) : sqlite3_errstr(code);
    return vm_fail(vm, ATOM_RUNTIME_ERROR, NULL, (Location){ 0 }, "SQLite: %s", message);
}

static void close_database(void *object, void *context)
{
    (void)context;
    Database *database = object;
    if (database->handle)
    {
        sqlite3_close_v2(database->handle);
    }
    database->handle = NULL;
}

static int authorize(void *context, int action, const char *a, const char *b, const char *c, const char *d)
{
    (void)context;
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    return action == SQLITE_ATTACH || action == SQLITE_DETACH ? SQLITE_DENY : SQLITE_OK;
}

static Database *owned(AtomVM *vm, AtomValue value)
{
    if (value.type == ATOM_DATABASE)
    {
        Database *db = (Database *)value.as.object;
        if (db->owner == vm->identity && db->handle)
        {
            return db;
        }
    }
    atom_error(vm, "expected an open database owned by this VM");
    return NULL;
}

static AtomStatus open_database(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc > 2 || (argc == 2 && argv[1].type != ATOM_BOOL))
    {
        return atom_error(vm, "sqlite.open expects an optional filename and read-only boolean");
    }
    const char *path = ":memory:";
    size_t length;
    if (argc && (!atom_string_bytes(argv[0], &path, &length) || !length || memchr(path, 0, length)))
    {
        return atom_error(vm, "invalid SQLite filename");
    }
    if (strcmp(path, ":memory:") && !vm->config.allow_files)
    {
        return atom_error(vm, "file-backed SQLite requires filesystem access");
    }
    void *owner = vm_identity(vm);
    Database *db = mem_alloc(sizeof(*db));
    if (!db || !owner)
    {
        return ATOM_NO_MEMORY;
    }
    int flags =
        argc == 2 && argv[1].as.boolean ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE;
    int code = sqlite3_open_v2(path, &db->handle, flags | SQLITE_OPEN_EXRESCODE | SQLITE_OPEN_NOMUTEX, NULL);
    if (code != SQLITE_OK)
    {
        AtomStatus status = error(vm, db->handle, code);
        close_database(db, NULL);
        return status;
    }
    db->owner = owner;
    mem_finalize(db, close_database);
    sqlite3_db_config(db->handle, SQLITE_DBCONFIG_DEFENSIVE, 1, NULL);
    sqlite3_db_config(db->handle, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, NULL);
    if (!vm->config.allow_files)
    {
        sqlite3_set_authorizer(db->handle, authorize, NULL);
    }
    *out = value_object(ATOM_DATABASE, db);
    return ATOM_OK;
}

static AtomStatus close_handle(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 1)
    {
        return atom_error(vm, "sqlite.close expects one database");
    }
    Database *db = owned(vm, argv[0]);
    if (!db)
    {
        return ATOM_RUNTIME_ERROR;
    }
    if (db->transactions)
    {
        return atom_error(vm, "database has an active transaction");
    }
    int code = sqlite3_close(db->handle);
    if (code != SQLITE_OK)
    {
        return error(vm, db->handle, code);
    }
    db->handle = NULL;
    *out = atom_null();
    return ATOM_OK;
}

static AtomStatus parameter(AtomVM *vm, sqlite3_stmt *statement, int index, AtomValue value)
{
    int code;
    switch (value.type)
    {
    case ATOM_NULL:
        code = sqlite3_bind_null(statement, index);
        break;
    case ATOM_BOOL:
        code = sqlite3_bind_int(statement, index, value.as.boolean);
        break;
    case ATOM_INT:
        code = sqlite3_bind_int64(statement, index, value.as.integer);
        break;
    case ATOM_UINT:
        if (value.as.unsigned_integer > INT64_MAX)
        {
            return atom_error(vm, "SQLite integer is out of range");
        }
        code = sqlite3_bind_int64(statement, index, (sqlite3_int64)value.as.unsigned_integer);
        break;
    case ATOM_FLOAT:
        code = sqlite3_bind_double(statement, index, value.as.real);
        break;
    case ATOM_CHAR:
    case ATOM_STRING:
    case ATOM_PACKED:
    {
        ByteSpan input;
        AtomStatus status = bytes_read(vm, value, &input);
        if (status != ATOM_OK)
        {
            return status;
        }
        code =
            value.type == ATOM_PACKED
                ? sqlite3_bind_blob64(statement, index, input.data, input.length, SQLITE_TRANSIENT)
                : sqlite3_bind_text64(
                      statement, index, (const char *)input.data, input.length, SQLITE_TRANSIENT, SQLITE_UTF8);
        break;
    }
    default:
        return atom_error(vm, "SQLite parameter requires a scalar or byte sequence");
    }
    return code == SQLITE_OK ? ATOM_OK : error(vm, sqlite3_db_handle(statement), code);
}

static AtomStatus row(AtomVM *vm, sqlite3_stmt *statement, AtomValue *out)
{
    AtomStatus status = table_new(ATOM_DICT, out);
    for (int i = 0; status == ATOM_OK && i < sqlite3_column_count(statement); ++i)
    {
        AtomValue value = atom_null();
        switch (sqlite3_column_type(statement, i))
        {
        case SQLITE_INTEGER:
            value = atom_int(sqlite3_column_int64(statement, i));
            break;
        case SQLITE_FLOAT:
            value = atom_float(sqlite3_column_double(statement, i));
            break;
        case SQLITE_TEXT:
        {
            const unsigned char *text = sqlite3_column_text(statement, i);
            if (!text)
            {
                status = ATOM_NO_MEMORY;
                break;
            }
            status = atom_string((const char *)text, (size_t)sqlite3_column_bytes(statement, i), &value);
            if (status == ATOM_RUNTIME_ERROR)
            {
                status = atom_error(vm, "SQLite text is not valid UTF-8");
            }
            break;
        }
        case SQLITE_BLOB:
        {
            const void *bytes = sqlite3_column_blob(statement, i);
            status = bytes_copy(vm, bytes, (size_t)sqlite3_column_bytes(statement, i), &value);
            break;
        }
        default:
            break;
        }
        const char *name = sqlite3_column_name(statement, i);
        if (status == ATOM_OK)
        {
            status = name ? module_value(vm, *out, name, value) : ATOM_NO_MEMORY;
        }
    }
    return status;
}

static int check_interrupt(void *context)
{
    AtomVM *vm = context;
    return atomic_load_explicit(&vm->interrupted, memory_order_relaxed);
}

static AtomStatus statement(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    bool query = ctx != NULL;
    const char *text;
    size_t length;
    if (argc < 2 || argc > 3 || !atom_string_bytes(argv[1], &text, &length) || !length || length > INT_MAX ||
        memchr(text, 0, length) || (argc == 3 && argv[2].type != ATOM_ARRAY))
    {
        return atom_error(vm, "expected database, SQL statement, and optional parameter array");
    }
    Database *db = owned(vm, argv[0]);
    if (!db)
    {
        return ATOM_RUNTIME_ERROR;
    }
    sqlite3_stmt *prepared = NULL;
    const char *tail;
    int code = sqlite3_prepare_v3(db->handle, text, (int)length, 0, &prepared, &tail);
    if (code != SQLITE_OK)
    {
        return error(vm, db->handle, code);
    }
    AtomStatus status = ATOM_OK;
    while (tail < text + length && (*tail == ' ' || *tail == '\n' || *tail == '\r' || *tail == '\t'))
    {
        ++tail;
    }
    if (!prepared || tail != text + length)
    {
        status = atom_error(vm, "expected exactly one SQL statement");
    }
    Table *parameters = argc == 3 ? (Table *)argv[2].as.object : NULL;
    size_t count = parameters ? parameters->length : 0;
    if (status == ATOM_OK && count != (size_t)sqlite3_bind_parameter_count(prepared))
    {
        status = atom_error(vm, "SQLite parameter count differs from the statement");
    }
    for (size_t i = 0; status == ATOM_OK && i < count; ++i)
    {
        status = parameter(vm, prepared, (int)i + 1, parameters->items[i]);
    }
    if (status == ATOM_OK && query)
    {
        status = table_new(ATOM_ARRAY, out);
    }
    sqlite3_int64 changes = sqlite3_total_changes64(db->handle);
    sqlite3_progress_handler(db->handle, 1000, check_interrupt, vm);
    if (status == ATOM_OK)
    {
        while ((code = sqlite3_step(prepared)) == SQLITE_ROW && status == ATOM_OK)
        {
            if (query)
            {
                AtomValue record;
                status = row(vm, prepared, &record);
                if (status == ATOM_OK)
                {
                    status = table_append(vm, *out, record);
                }
            }
            if (status != ATOM_OK)
            {
                break;
            }
        }
        if (status == ATOM_OK && code != SQLITE_DONE)
        {
            status = code == SQLITE_INTERRUPT ? ATOM_INTERRUPTED : error(vm, db->handle, code);
        }
    }
    sqlite3_progress_handler(db->handle, 0, NULL, NULL);
    sqlite3_finalize(prepared);
    if (!query && status == ATOM_OK)
    {
        *out = atom_int(sqlite3_total_changes64(db->handle) - changes);
    }
    return status;
}

static AtomStatus transaction(AtomVM *vm, void *ctx, size_t argc, const AtomValue *argv, AtomValue *out)
{
    (void)ctx;
    if (argc != 2 || argv[1].type != ATOM_FUNCTION)
    {
        return atom_error(vm, "sqlite.transaction expects database and function");
    }
    Database *db = owned(vm, argv[0]);
    if (!db)
    {
        return ATOM_RUNTIME_ERROR;
    }
    char begin[64], commit[64], rollback[112];
    unsigned long long id = (unsigned long long)db->next_point++;
    snprintf(begin, sizeof(begin), "SAVEPOINT atom_%llu", id);
    snprintf(commit, sizeof(commit), "RELEASE atom_%llu", id);
    snprintf(rollback, sizeof(rollback), "ROLLBACK TO atom_%llu; RELEASE atom_%llu", id, id);
    int code = sqlite3_exec(db->handle, begin, NULL, NULL, NULL);
    if (code != SQLITE_OK)
    {
        return error(vm, db->handle, code);
    }
    ++db->transactions;
    AtomStatus status = vm_execute(vm, argv[1], 1, argv, out);
    --db->transactions;
    if (status == ATOM_OK)
    {
        code = sqlite3_exec(db->handle, commit, NULL, NULL, NULL);
        if (code != SQLITE_OK)
        {
            status = error(vm, db->handle, code);
        }
    }
    if (status != ATOM_OK)
    {
        sqlite3_exec(db->handle, rollback, NULL, NULL, NULL);
    }
    return status;
}

AtomStatus sqlite_module(AtomVM *vm)
{
    static const NativeEntry entries[] = {
        { "open", open_database, NULL }, { "close", close_handle, NULL },      { "exec", statement, NULL },
        { "query", statement, "query" }, { "transaction", transaction, NULL },
    };
    AtomValue module;
    AtomStatus status = table_new(ATOM_DICT, &module);
    if (status == ATOM_OK)
    {
        status = module_functions(vm, module, entries, sizeof(entries) / sizeof(*entries));
    }
    return status == ATOM_OK ? atom_register_module(vm, "sqlite", module) : status;
}

/* Copyright (c) 2026 horsicq@gmail.com
 * SPDX-License-Identifier: MIT */
/* SPDX-License-Identifier: MIT */
#include "xxsql/xxsql.h"
#include "xxfclib/memory/xx_memory.h"
#include "xxfclib/data/xx_pd.h"
#include "sqlite3.h"
#include <limits.h>
#if defined(_WIN32) && !defined(XXSQL_STATIC) && defined(XXFC_STATIC)
#include <windows.h>
#include <xxfclib/global/xx_global.h>

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)instance;
    if (reason == DLL_PROCESS_DETACH && reserved == NULL) xx_global_release_thread_slots();
    return TRUE;
}
#endif

struct xxsql_db {
    sqlite3 *handle;
    int error_code;
    char error[512];
    xx_pd_struct *pd;
    xxsql_progress_fn progress_callback;
    void *progress_user_data;
    xx_pd_struct *active_pd;
    int in_operation;
};

enum xxsql_stmt_state {
    STMT_READY,
    STMT_ROW,
    STMT_DONE,
    STMT_ERROR
};
struct xxsql_stmt {
    sqlite3_stmt *handle;
    xxsql_db *db;
    enum xxsql_stmt_state state;
};

static xxsql_result map_result(int code)
{
    switch (code & 0xff) {
        case SQLITE_OK: return XXSQL_OK;
        case SQLITE_ROW: return XXSQL_ROW;
        case SQLITE_DONE: return XXSQL_DONE;
        case SQLITE_NOMEM: return XXSQL_NOMEM;
        case SQLITE_BUSY:
        case SQLITE_LOCKED: return XXSQL_BUSY;
        case SQLITE_READONLY: return XXSQL_READONLY;
        case SQLITE_IOERR:
        case SQLITE_CANTOPEN:
        case SQLITE_FULL: return XXSQL_IO;
        case SQLITE_CONSTRAINT: return XXSQL_CONSTRAINT;
        case SQLITE_RANGE:
        case SQLITE_TOOBIG: return XXSQL_RANGE;
        case SQLITE_MISUSE: return XXSQL_INVALID;
        case SQLITE_INTERRUPT: return XXSQL_CANCELLED;
        default: return XXSQL_ERROR;
    }
}

static xxsql_result record_error(xxsql_db *db, int code, const char *message)
{
    if (db) {
        size_t n = 0;
        db->error_code = code;
        if (message) {
            while (message[n] && n < sizeof(db->error) - 1) ++n;
            xx_mem_copy(db->error, message, n);
        }
        db->error[n] = '\0';
        if (code == SQLITE_OK || code == SQLITE_ROW || code == SQLITE_DONE) xx_pd_clear_error(db->active_pd ? db->active_pd : db->pd);
        else xx_pd_set_error(db->active_pd ? db->active_pd : db->pd, map_result(code), db->error);
    }
    return map_result(code);
}

static xxsql_result result(xxsql_db *db, int code)
{
    if (code == SQLITE_OK || code == SQLITE_ROW || code == SQLITE_DONE) {
        record_error(db, SQLITE_OK, "");
        return map_result(code);
    }
    return record_error(db, code, sqlite3_errmsg(db->handle));
}

typedef struct xxsql_operation {
    xxsql_db *db;
    xx_pd_struct *pd;
    xx_pd_struct local_pd;
    xx_pd_observer previous_observer;
    uint64_t ticks;
    int level, observing, started;
} xxsql_operation;

static int connection_idle(xxsql_db *db)
{
    if (!db->in_operation) return 1;
    record_error(db, SQLITE_MISUSE, "Do not reenter a connection from its progress callback");
    return 0;
}

static int progress_stopped(xx_pd_struct *pd)
{
    if (!xx_pd_is_stopped(pd)) return 0;
    /* is_stopped polls observers but does not latch their return value. */
    pd->is_stop = true;
    return 1;
}

static bool progress_observer(const xx_pd_struct *pd, void *user_data)
{
    xxsql_operation *operation = (xxsql_operation *)user_data;
    xxsql_db *db = operation->db;
    int stopped = db->progress_callback(pd, db->progress_user_data);
    if (stopped) operation->pd->is_stop = true;
    return stopped != 0;
}

static int sqlite_progress(void *user_data)
{
    xxsql_operation *operation = (xxsql_operation *)user_data;
    if (operation->ticks != UINT64_MAX) ++operation->ticks;
    xx_pd_set_current(operation->pd, operation->level, operation->ticks);
    /* Poll even when every caller-owned level is occupied. */
    return progress_stopped(operation->pd);
}

static int operation_begin(xxsql_db *db, xxsql_operation *operation, const char *status)
{
    xx_mem_zero(operation, sizeof(*operation));
    operation->db = db;
    operation->level = -1;
    if (!connection_idle(db)) return SQLITE_MISUSE;
    operation->started = 1;
    operation->pd = db->pd;
    if (db->progress_callback) {
        if (!operation->pd) operation->pd = &operation->local_pd;
        operation->previous_observer = xx_pd_set_observer(operation->pd, progress_observer, operation);
        operation->observing = 1;
    }
    db->in_operation = 1;
    db->active_pd = operation->pd;
    xx_pd_clear_error(operation->pd);
    if (progress_stopped(operation->pd)) return SQLITE_INTERRUPT;
    operation->level = xx_pd_enter_level(operation->pd, 0, status);
    if (progress_stopped(operation->pd)) return SQLITE_INTERRUPT;
    if (operation->pd) sqlite3_progress_handler(db->handle, 1000, sqlite_progress, operation);
    return SQLITE_OK;
}

static xxsql_result operation_end(xxsql_operation *operation, int code, const char *message)
{
    xxsql_db *db = operation->db;
    xxsql_result rc;
    if (!operation->started) return XXSQL_INVALID;
    if (operation->pd) sqlite3_progress_handler(db->handle, 0, NULL, NULL);
    /* Preserve SQLite's result if completion notifications request a late stop. */
    rc = message ? record_error(db, code, message) : result(db, code);
    xx_pd_leave_level(operation->pd, operation->level);
    if (operation->observing) xx_pd_set_observer(operation->previous_observer.progress, operation->previous_observer.callback, operation->previous_observer.user_data);
    db->active_pd = NULL;
    db->in_operation = 0;
    return rc;
}

xxsql_result xxsql_open(const char *path, unsigned flags, xxsql_db **out_db)
{
    xxsql_db *db;
    int native_flags, code;
    if (!out_db) return XXSQL_INVALID;
    *out_db = NULL;
    if (!path) return XXSQL_INVALID;
    if (!flags) flags = XXSQL_OPEN_READWRITE | XXSQL_OPEN_CREATE;
    if ((flags & ~(XXSQL_OPEN_READONLY | XXSQL_OPEN_READWRITE | XXSQL_OPEN_CREATE)) ||
        ((flags & XXSQL_OPEN_READONLY) && (flags & (XXSQL_OPEN_READWRITE | XXSQL_OPEN_CREATE))) || !(flags & (XXSQL_OPEN_READONLY | XXSQL_OPEN_READWRITE)))
        return XXSQL_INVALID;
    native_flags = (flags & XXSQL_OPEN_READONLY) ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE;
    if (flags & XXSQL_OPEN_CREATE) native_flags |= SQLITE_OPEN_CREATE;
    /* Serialized SQLite access is an extra guard; callers still serialize the
     * wrapper's per-connection error buffer and statement state themselves. */
    native_flags |= SQLITE_OPEN_FULLMUTEX;
    db = (xxsql_db *)xx_mem_calloc(1, sizeof(*db));
    if (!db) return XXSQL_NOMEM;
    code = sqlite3_open_v2(path, &db->handle, native_flags, NULL);
    if (code != SQLITE_OK) {
        if (db->handle) sqlite3_close(db->handle);
        xx_mem_free(db);
        return map_result(code);
    }
    sqlite3_extended_result_codes(db->handle, 1);
    *out_db = db;
    return XXSQL_OK;
}

xxsql_result xxsql_close(xxsql_db *db)
{
    int code;
    if (!db) return XXSQL_OK;
    if (!connection_idle(db)) return XXSQL_INVALID;
    code = sqlite3_close(db->handle);
    if (code != SQLITE_OK) return result(db, code);
    record_error(db, SQLITE_OK, "");
    xx_mem_free(db);
    return XXSQL_OK;
}

const char *xxsql_error(const xxsql_db *db)
{
    return db ? db->error : "Invalid database";
}

int xxsql_native_error(const xxsql_db *db)
{
    return db ? db->error_code : SQLITE_MISUSE;
}

const char *xxsql_version(void)
{
    return sqlite3_libversion();
}

xxsql_result xxsql_busy_timeout(xxsql_db *db, int milliseconds)
{
    if (!db) return XXSQL_INVALID;
    if (!connection_idle(db)) return XXSQL_INVALID;
    if (milliseconds < 0) return record_error(db, SQLITE_MISUSE, "Timeout must not be negative");
    return result(db, sqlite3_busy_timeout(db->handle, milliseconds));
}

xxsql_result xxsql_set_progress(xxsql_db *db, xx_pd_struct *pd, xxsql_progress_fn callback, void *user_data)
{
    if (!db) return XXSQL_INVALID;
    if (!connection_idle(db)) return XXSQL_INVALID;
    db->pd = pd;
    db->progress_callback = callback;
    db->progress_user_data = user_data;
    return record_error(db, SQLITE_OK, "");
}

xxsql_result xxsql_exec(xxsql_db *db, const char *sql)
{
    xxsql_operation operation;
    int code;
    if (!db) return XXSQL_INVALID;
    if (!connection_idle(db)) return XXSQL_INVALID;
    if (!sql) return record_error(db, SQLITE_MISUSE, "SQL must not be NULL");
    code = operation_begin(db, &operation, "Executing SQL");
    if (code != SQLITE_OK) return operation_end(&operation, code, "SQL operation cancelled");
    code = sqlite3_exec(db->handle, sql, NULL, NULL, NULL);
    return operation_end(&operation, code, NULL);
}

xxsql_result xxsql_begin(xxsql_db *db)
{
    return xxsql_exec(db, "BEGIN");
}
xxsql_result xxsql_commit(xxsql_db *db)
{
    return xxsql_exec(db, "COMMIT");
}
xxsql_result xxsql_rollback(xxsql_db *db)
{
    if (!db) return XXSQL_INVALID;
    if (!connection_idle(db)) return XXSQL_INVALID;
    /* Cleanup must remain possible after a latched stop request. */
    return result(db, sqlite3_exec(db->handle, "ROLLBACK", NULL, NULL, NULL));
}
int64_t xxsql_last_insert_id(const xxsql_db *db)
{
    return db ? (int64_t)sqlite3_last_insert_rowid(db->handle) : 0;
}
int64_t xxsql_changes(const xxsql_db *db)
{
    return db ? (int64_t)sqlite3_changes64(db->handle) : 0;
}

xxsql_result xxsql_prepare(xxsql_db *db, const char *sql, xxsql_stmt **out_stmt, const char **tail)
{
    sqlite3_stmt *native = NULL;
    xxsql_stmt *stmt;
    xxsql_operation operation;
    int code;
    if (out_stmt) *out_stmt = NULL;
    if (tail) *tail = sql;
    if (!db) return XXSQL_INVALID;
    if (!connection_idle(db)) return XXSQL_INVALID;
    if (!sql || !out_stmt) return record_error(db, SQLITE_MISUSE, "SQL and statement output are required");
    code = operation_begin(db, &operation, "Preparing SQL");
    if (code != SQLITE_OK) return operation_end(&operation, code, "SQL operation cancelled");
    code = sqlite3_prepare_v2(db->handle, sql, -1, &native, tail);
    if (code != SQLITE_OK) {
        if (native) sqlite3_finalize(native);
        return operation_end(&operation, code, NULL);
    }
    if (!native) return operation_end(&operation, SQLITE_OK, NULL);
    stmt = (xxsql_stmt *)xx_mem_calloc(1, sizeof(*stmt));
    if (!stmt) {
        sqlite3_finalize(native);
        return operation_end(&operation, SQLITE_NOMEM, "Unable to allocate statement");
    }
    stmt->handle = native;
    stmt->db = db;
    stmt->state = STMT_READY;
    *out_stmt = stmt;
    return operation_end(&operation, SQLITE_OK, NULL);
}

xxsql_result xxsql_finalize(xxsql_stmt *stmt)
{
    xxsql_result rc;
    if (!stmt) return XXSQL_OK;
    if (!connection_idle(stmt->db)) return XXSQL_INVALID;
    rc = result(stmt->db, sqlite3_finalize(stmt->handle));
    xx_mem_free(stmt);
    return rc;
}

xxsql_result xxsql_step(xxsql_stmt *stmt)
{
    xxsql_operation operation;
    int code;
    if (!stmt) return XXSQL_INVALID;
    if (!connection_idle(stmt->db)) return XXSQL_INVALID;
    if (stmt->state == STMT_DONE || stmt->state == STMT_ERROR) return record_error(stmt->db, SQLITE_MISUSE, "Reset the statement before executing it again");
    code = operation_begin(stmt->db, &operation, "Stepping SQL");
    if (code != SQLITE_OK) {
        stmt->state = STMT_ERROR;
        return operation_end(&operation, code, "SQL operation cancelled");
    }
    code = sqlite3_step(stmt->handle);
    stmt->state = code == SQLITE_ROW ? STMT_ROW : code == SQLITE_DONE ? STMT_DONE : STMT_ERROR;
    return operation_end(&operation, code, NULL);
}

xxsql_result xxsql_reset(xxsql_stmt *stmt)
{
    int code;
    if (!stmt) return XXSQL_INVALID;
    if (!connection_idle(stmt->db)) return XXSQL_INVALID;
    code = sqlite3_reset(stmt->handle);
    stmt->state = STMT_READY;
    return result(stmt->db, code);
}

static int binding_ready(xxsql_stmt *stmt)
{
    if (!stmt) return 0;
    if (!connection_idle(stmt->db)) return 0;
    if (stmt->state != STMT_READY) {
        record_error(stmt->db, SQLITE_MISUSE, "Reset the statement before changing bindings");
        return 0;
    }
    return 1;
}

xxsql_result xxsql_clear_bindings(xxsql_stmt *stmt)
{
    if (!binding_ready(stmt)) return XXSQL_INVALID;
    return result(stmt->db, sqlite3_clear_bindings(stmt->handle));
}
int xxsql_parameter_count(const xxsql_stmt *stmt)
{
    return stmt ? sqlite3_bind_parameter_count(stmt->handle) : 0;
}
int xxsql_parameter_index(const xxsql_stmt *stmt, const char *name)
{
    return stmt && name ? sqlite3_bind_parameter_index(stmt->handle, name) : 0;
}
xxsql_result xxsql_bind_null(xxsql_stmt *stmt, int index)
{
    if (!binding_ready(stmt)) return XXSQL_INVALID;
    return result(stmt->db, sqlite3_bind_null(stmt->handle, index));
}
xxsql_result xxsql_bind_int64(xxsql_stmt *stmt, int index, int64_t value)
{
    if (!binding_ready(stmt)) return XXSQL_INVALID;
    return result(stmt->db, sqlite3_bind_int64(stmt->handle, index, (sqlite3_int64)value));
}
xxsql_result xxsql_bind_double(xxsql_stmt *stmt, int index, double value)
{
    if (!binding_ready(stmt)) return XXSQL_INVALID;
    return result(stmt->db, sqlite3_bind_double(stmt->handle, index, value));
}
xxsql_result xxsql_bind_text(xxsql_stmt *stmt, int index, const char *text, size_t length)
{
    if (!binding_ready(stmt)) return XXSQL_INVALID;
    if (!text && length) return record_error(stmt->db, SQLITE_MISUSE, "Nonempty text needs data");
    if (length > INT_MAX) return record_error(stmt->db, SQLITE_TOOBIG, "Text exceeds the supported length");
    return result(stmt->db, sqlite3_bind_text(stmt->handle, index, text ? text : "", (int)length, SQLITE_TRANSIENT));
}
xxsql_result xxsql_bind_blob(xxsql_stmt *stmt, int index, const void *data, size_t length)
{
    if (!binding_ready(stmt)) return XXSQL_INVALID;
    if (!data && length) return record_error(stmt->db, SQLITE_MISUSE, "Nonempty blob needs data");
    if (length > INT_MAX) return record_error(stmt->db, SQLITE_TOOBIG, "Blob exceeds the supported length");
    return result(stmt->db, sqlite3_bind_blob(stmt->handle, index, data ? data : "", (int)length, SQLITE_TRANSIENT));
}

static int valid_column(const xxsql_stmt *stmt, int column, int need_row)
{
    if (!stmt) return 0;
    if (!connection_idle(stmt->db)) return 0;
    if (column < 0 || column >= sqlite3_column_count(stmt->handle)) {
        record_error(stmt->db, SQLITE_RANGE, "Column index out of range");
        return 0;
    }
    if (need_row && stmt->state != STMT_ROW) {
        record_error(stmt->db, SQLITE_MISUSE, "Column values require a current row");
        return 0;
    }
    return 1;
}
int xxsql_column_count(const xxsql_stmt *stmt)
{
    return stmt ? sqlite3_column_count(stmt->handle) : 0;
}
const char *xxsql_column_name(const xxsql_stmt *stmt, int column)
{
    return valid_column(stmt, column, 0) ? sqlite3_column_name(stmt->handle, column) : NULL;
}
xxsql_type xxsql_column_type(const xxsql_stmt *stmt, int column)
{
    if (!valid_column(stmt, column, 1)) return XXSQL_NULL;
    switch (sqlite3_column_type(stmt->handle, column)) {
        case SQLITE_INTEGER: return XXSQL_INTEGER;
        case SQLITE_FLOAT: return XXSQL_FLOAT;
        case SQLITE_TEXT: return XXSQL_TEXT;
        case SQLITE_BLOB: return XXSQL_BLOB;
        default: return XXSQL_NULL;
    }
}
int64_t xxsql_column_int64(const xxsql_stmt *stmt, int column)
{
    return valid_column(stmt, column, 1) ? (int64_t)sqlite3_column_int64(stmt->handle, column) : 0;
}
double xxsql_column_double(const xxsql_stmt *stmt, int column)
{
    return valid_column(stmt, column, 1) ? sqlite3_column_double(stmt->handle, column) : 0.0;
}
const char *xxsql_column_text(const xxsql_stmt *stmt, int column, size_t *length)
{
    const char *text;
    if (length) *length = 0;
    if (!valid_column(stmt, column, 1)) return NULL;
    text = (const char *)sqlite3_column_text(stmt->handle, column);
    if (!text && sqlite3_errcode(stmt->db->handle) == SQLITE_NOMEM) {
        record_error(stmt->db, SQLITE_NOMEM, "Unable to convert column to text");
        return NULL;
    }
    if (length) *length = (size_t)sqlite3_column_bytes(stmt->handle, column);
    return text;
}
const void *xxsql_column_blob(const xxsql_stmt *stmt, int column, size_t *length)
{
    const void *data;
    if (length) *length = 0;
    if (!valid_column(stmt, column, 1)) return NULL;
    data = sqlite3_column_blob(stmt->handle, column);
    if (!data && sqlite3_errcode(stmt->db->handle) == SQLITE_NOMEM) {
        record_error(stmt->db, SQLITE_NOMEM, "Unable to convert column to blob");
        return NULL;
    }
    if (length) *length = (size_t)sqlite3_column_bytes(stmt->handle, column);
    return data;
}

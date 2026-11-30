/* Copyright (c) 2026 horsicq@gmail.com
 * SPDX-License-Identifier: MIT */
/* SPDX-License-Identifier: MIT */
#ifndef XXSQL_H
#define XXSQL_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && !defined(XXSQL_STATIC)
#if defined(XXSQL_BUILDING_LIBRARY)
#define XXSQL_API __declspec(dllexport)
#else
#define XXSQL_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) && !defined(XXSQL_STATIC)
#define XXSQL_API __attribute__((visibility("default")))
#else
#define XXSQL_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xxsql_db xxsql_db;
typedef struct xxsql_stmt xxsql_stmt;
struct xx_pd_struct;
/* Called synchronously on the SQL thread; nonzero requests cancellation. */
typedef int (*xxsql_progress_fn)(const struct xx_pd_struct *pd, void *user_data);

typedef enum xxsql_result {
    XXSQL_OK = 0,
    XXSQL_ROW = 1,
    XXSQL_DONE = 2,
    XXSQL_ERROR = -1,
    XXSQL_INVALID = -2,
    XXSQL_NOMEM = -3,
    XXSQL_BUSY = -4,
    XXSQL_READONLY = -5,
    XXSQL_IO = -6,
    XXSQL_CONSTRAINT = -7,
    XXSQL_RANGE = -8,
    XXSQL_CANCELLED = -9 /* SQLite interruption or a pre-execution stop */
} xxsql_result;

enum xxsql_open_flags {
    XXSQL_OPEN_READONLY = 1u,
    XXSQL_OPEN_READWRITE = 2u,
    XXSQL_OPEN_CREATE = 4u
};

typedef enum xxsql_type {
    XXSQL_NULL = 0,
    XXSQL_INTEGER = 1,
    XXSQL_FLOAT = 2,
    XXSQL_TEXT = 3,
    XXSQL_BLOB = 4
} xxsql_type;

/* Paths and SQL are UTF-8. ":memory:" creates an in-memory database.
 * flags == 0 means READWRITE | CREATE. On failure, *out_db is NULL.
 * One connection and its statements must be used by one thread at a time. */
XXSQL_API xxsql_result xxsql_open(const char *path, unsigned flags, xxsql_db **out_db);
/* BUSY leaves the connection open: finalize its statements, then retry. */
XXSQL_API xxsql_result xxsql_close(xxsql_db *db);
XXSQL_API const char *xxsql_error(const xxsql_db *db);
XXSQL_API int xxsql_native_error(const xxsql_db *db);
XXSQL_API const char *xxsql_version(void);
XXSQL_API xxsql_result xxsql_busy_timeout(xxsql_db *db, int milliseconds);

/* Attach caller-owned xxfclib progress/cancellation/error state to this
 * connection until replaced or closed. Initialize PD to zero; existing busy
 * records, user_data and is_stop are preserved. Include <xxfclib/data/xx_pd.h>
 * to access its fields. A callback without PD uses fresh temporary state for
 * each operation. NULL PD and callback disable progress support.
 * prepare/exec/step report indeterminate SQLite checkpoint counts (total 0).
 * Callback execution is synchronous; do not reenter this connection or modify
 * progress records. Return nonzero to cancel. Cancellation is cooperative;
 * busy waits and individual OS calls can finish before the next checkpoint.
 * Reset, finalize, close and dedicated rollback remain available when stopped.
 * Cancellation follows SQLite transaction semantics: an exec batch is not
 * atomic, and interrupted writes can roll back an entire explicit transaction. */
XXSQL_API xxsql_result xxsql_set_progress(xxsql_db *db, struct xx_pd_struct *pd, xxsql_progress_fn callback, void *user_data);

/* Execute zero or more SQL statements, discarding result rows. */
XXSQL_API xxsql_result xxsql_exec(xxsql_db *db, const char *sql);
XXSQL_API xxsql_result xxsql_begin(xxsql_db *db);
XXSQL_API xxsql_result xxsql_commit(xxsql_db *db);
XXSQL_API xxsql_result xxsql_rollback(xxsql_db *db);
XXSQL_API int64_t xxsql_last_insert_id(const xxsql_db *db);
XXSQL_API int64_t xxsql_changes(const xxsql_db *db);

/* Prepare the first statement. tail, when supplied, points into sql at the
 * unconsumed text. Empty/comment-only SQL succeeds with *out_stmt == NULL.
 * Finalize every statement before closing its connection. */
XXSQL_API xxsql_result xxsql_prepare(xxsql_db *db, const char *sql, xxsql_stmt **out_stmt, const char **tail);
XXSQL_API xxsql_result xxsql_finalize(xxsql_stmt *stmt);
/* step returns ROW, DONE or an error. After DONE or an error call reset before
 * executing again, including after a pre-execution cancellation. reset
 * preserves bindings; clear_bindings removes them. Reset/finalize may report
 * a preceding interruption as CANCELLED while still completing cleanup. */
XXSQL_API xxsql_result xxsql_step(xxsql_stmt *stmt);
XXSQL_API xxsql_result xxsql_reset(xxsql_stmt *stmt);
XXSQL_API xxsql_result xxsql_clear_bindings(xxsql_stmt *stmt);
XXSQL_API int xxsql_parameter_count(const xxsql_stmt *stmt);
/* Name includes its SQL prefix, e.g. ":name". Returns 0 if not found. */
XXSQL_API int xxsql_parameter_index(const xxsql_stmt *stmt, const char *name);

/* Parameter indices start at 1. Text/blob input is copied, so the caller can
 * release it immediately. Explicit lengths preserve embedded NUL bytes.
 * NULL data with length 0 binds an empty text/blob; use bind_null for SQL NULL. */
XXSQL_API xxsql_result xxsql_bind_null(xxsql_stmt *stmt, int index);
XXSQL_API xxsql_result xxsql_bind_int64(xxsql_stmt *stmt, int index, int64_t value);
XXSQL_API xxsql_result xxsql_bind_double(xxsql_stmt *stmt, int index, double value);
XXSQL_API xxsql_result xxsql_bind_text(xxsql_stmt *stmt, int index, const char *text, size_t length);
XXSQL_API xxsql_result xxsql_bind_blob(xxsql_stmt *stmt, int index, const void *data, size_t length);

/* Columns start at 0. Values are valid only after step returns ROW. Returned
 * data belongs to the statement and expires on step/reset/finalize or a
 * conversion of that column. Invalid access sets the connection error and
 * returns NULL/0/XXSQL_NULL. Names are available immediately after prepare. */
XXSQL_API int xxsql_column_count(const xxsql_stmt *stmt);
XXSQL_API const char *xxsql_column_name(const xxsql_stmt *stmt, int column);
XXSQL_API xxsql_type xxsql_column_type(const xxsql_stmt *stmt, int column);
XXSQL_API int64_t xxsql_column_int64(const xxsql_stmt *stmt, int column);
XXSQL_API double xxsql_column_double(const xxsql_stmt *stmt, int column);
XXSQL_API const char *xxsql_column_text(const xxsql_stmt *stmt, int column, size_t *length);
XXSQL_API const void *xxsql_column_blob(const xxsql_stmt *stmt, int column, size_t *length);

#ifdef __cplusplus
}
#endif
#endif

/* Copyright (c) 2026 horsicq@gmail.com
 * SPDX-License-Identifier: MIT */
/* SPDX-License-Identifier: MIT */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include <xxsql/xxsql.h>
#include <xxfclib/data/xx_pd.h>

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

static int failures;

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); \
        goto cleanup; \
    } \
} while (0)

#define CHECK_RESULT(expression, expected) do { \
    xxsql_result actual_result_ = (expression); \
    if (actual_result_ != (expected)) { \
        fprintf(stderr, "%s:%d: %s returned %d, expected %d\n", \
                __FILE__, __LINE__, #expression, (int)actual_result_, (int)(expected)); \
        goto cleanup; \
    } \
} while (0)

static xxsql_result finalize_statement(xxsql_stmt **statement)
{
    xxsql_stmt *owned = *statement;
    *statement = NULL;
    return xxsql_finalize(owned);
}

static xxsql_result close_database(xxsql_db **db)
{
    xxsql_result result = xxsql_close(*db);
    if (result == XXSQL_OK) *db = NULL;
    return result;
}

static int query_integer(xxsql_db *db, const char *sql, int64_t expected)
{
    xxsql_stmt *statement = NULL;
    int success = 0;
    CHECK_RESULT(xxsql_prepare(db, sql, &statement, NULL), XXSQL_OK);
    CHECK(statement != NULL);
    CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
    CHECK(xxsql_column_int64(statement, 0) == expected);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    success = 1;
cleanup:
    if (statement != NULL) {
        (void)xxsql_finalize(statement);
    }
    return success;
}

static int test_typed_values(void)
{
    xxsql_db *db = NULL;
    xxsql_stmt *statement = NULL;
    char text[] = {'a', '\0', 'b'};
    unsigned char blob[] = {0, 0x7f, 0xff};
    const unsigned char expected_blob[] = {0, 0x7f, 0xff};
    const char expected_text[] = {'a', '\0', 'b'};
    const void *value;
    size_t length;
    int success = 0;
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    CHECK(xxsql_version() != NULL && *xxsql_version() != '\0');
    CHECK_RESULT(xxsql_busy_timeout(db, 25), XXSQL_OK);
    CHECK_RESULT(xxsql_busy_timeout(db, -1), XXSQL_INVALID);
    CHECK_RESULT(xxsql_exec(db,
        "CREATE TABLE values_test(id INTEGER PRIMARY KEY, n INTEGER, f REAL,"
        " t TEXT, b BLOB, absent, empty_text TEXT, empty_blob BLOB)"), XXSQL_OK);
    CHECK_RESULT(xxsql_prepare(db,
        "INSERT INTO values_test(n,f,t,b,absent,empty_text,empty_blob)"
        " VALUES(?1,?2,?3,?4,?5,?6,?7)", &statement, NULL), XXSQL_OK);
    CHECK(xxsql_parameter_count(statement) == 7);
    CHECK_RESULT(xxsql_bind_int64(statement, 1, INT64_C(-8000000000000000000)), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_double(statement, 2, 3.125), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_text(statement, 3, text, sizeof(text)), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_blob(statement, 4, blob, sizeof(blob)), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_null(statement, 5), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_text(statement, 6, NULL, 0), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_blob(statement, 7, NULL, 0), XXSQL_OK);
    memset(text, 'x', sizeof(text));
    memset(blob, 0x11, sizeof(blob));
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    CHECK(xxsql_last_insert_id(db) == 1);
    CHECK(xxsql_changes(db) == 1);
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    statement = NULL;
    CHECK_RESULT(xxsql_prepare(db,
        "SELECT n,f,t,b,absent,empty_text,empty_blob FROM values_test",
        &statement, NULL), XXSQL_OK);
    CHECK(xxsql_column_count(statement) == 7);
    CHECK(strcmp(xxsql_column_name(statement, 0), "n") == 0);
    CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
    CHECK(xxsql_column_type(statement, 0) == XXSQL_INTEGER);
    CHECK(xxsql_column_int64(statement, 0) == INT64_C(-8000000000000000000));
    CHECK(xxsql_column_type(statement, 1) == XXSQL_FLOAT);
    CHECK(xxsql_column_double(statement, 1) == 3.125);
    CHECK(xxsql_column_type(statement, 2) == XXSQL_TEXT);
    value = xxsql_column_text(statement, 2, &length);
    CHECK(value != NULL && length == sizeof(expected_text));
    CHECK(memcmp(value, expected_text, length) == 0);
    CHECK(xxsql_column_type(statement, 3) == XXSQL_BLOB);
    value = xxsql_column_blob(statement, 3, &length);
    CHECK(value != NULL && length == sizeof(expected_blob));
    CHECK(memcmp(value, expected_blob, length) == 0);
    CHECK(xxsql_column_type(statement, 4) == XXSQL_NULL);
    CHECK(xxsql_column_type(statement, 5) == XXSQL_TEXT);
    value = xxsql_column_text(statement, 5, &length);
    CHECK(value != NULL && length == 0);
    CHECK(xxsql_column_type(statement, 6) == XXSQL_BLOB);
    (void)xxsql_column_blob(statement, 6, &length);
    CHECK(length == 0);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    success = 1;
cleanup:
    if (statement != NULL) (void)xxsql_finalize(statement);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static int test_bindings_and_injection(void)
{
    static const char attack[] = "x'); DROP TABLE people; --";
    xxsql_db *db = NULL;
    xxsql_stmt *statement = NULL;
    size_t length;
    const char *text;
    int success = 0;
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "CREATE TABLE people(name TEXT)"), XXSQL_OK);
    CHECK_RESULT(xxsql_prepare(db, "INSERT INTO people VALUES(:name)", &statement, NULL), XXSQL_OK);
    CHECK(xxsql_parameter_index(statement, ":name") == 1);
    CHECK(xxsql_parameter_index(statement, ":missing") == 0);
    CHECK_RESULT(xxsql_bind_text(statement, 1, attack, sizeof(attack) - 1), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    CHECK_RESULT(xxsql_reset(statement), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    CHECK_RESULT(xxsql_reset(statement), XXSQL_OK);
    CHECK_RESULT(xxsql_clear_bindings(statement), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    statement = NULL;
    CHECK(query_integer(db, "SELECT count(*) FROM people", 3));
    CHECK(query_integer(db, "SELECT count(*) FROM people WHERE name IS NULL", 1));
    CHECK_RESULT(xxsql_prepare(db,
        "SELECT name FROM people WHERE name=:name", &statement, NULL), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_text(statement, 1, attack, sizeof(attack) - 1), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
    text = xxsql_column_text(statement, 0, &length);
    CHECK(text != NULL && length == sizeof(attack) - 1);
    CHECK(memcmp(text, attack, length) == 0);
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    statement = NULL;
    CHECK_RESULT(xxsql_prepare(db, "SELECT :p, :p, @q, $r", &statement, NULL), XXSQL_OK);
    CHECK(xxsql_parameter_count(statement) == 3);
    CHECK(xxsql_parameter_index(statement, ":p") == 1);
    CHECK(xxsql_parameter_index(statement, "@q") == 2);
    CHECK(xxsql_parameter_index(statement, "$r") == 3);
    CHECK_RESULT(xxsql_bind_int64(statement, 1, 42), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_text(statement, 2, "abc", 3), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_null(statement, 3), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
    CHECK(xxsql_column_int64(statement, 0) == 42);
    CHECK(xxsql_column_int64(statement, 1) == 42);
    CHECK(xxsql_column_type(statement, 2) == XXSQL_TEXT);
    CHECK(xxsql_column_type(statement, 3) == XXSQL_NULL);
    CHECK_RESULT(xxsql_reset(statement), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
    CHECK(xxsql_column_int64(statement, 0) == 42);
    CHECK_RESULT(xxsql_reset(statement), XXSQL_OK);
    CHECK_RESULT(xxsql_clear_bindings(statement), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
    CHECK(xxsql_column_type(statement, 0) == XXSQL_NULL);
    CHECK(xxsql_column_type(statement, 1) == XXSQL_NULL);
    CHECK(xxsql_column_type(statement, 2) == XXSQL_NULL);
    CHECK(xxsql_column_type(statement, 3) == XXSQL_NULL);
    success = 1;
cleanup:
    if (statement != NULL) (void)xxsql_finalize(statement);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static int test_transactions_and_errors(void)
{
    xxsql_db *db = NULL;
    xxsql_stmt *statement = NULL;
    int success = 0;
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "CREATE TABLE entries(value INTEGER UNIQUE)"), XXSQL_OK);
    CHECK_RESULT(xxsql_begin(db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO entries VALUES(1)"), XXSQL_OK);
    CHECK_RESULT(xxsql_rollback(db), XXSQL_OK);
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 0));
    CHECK_RESULT(xxsql_begin(db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO entries VALUES(1)"), XXSQL_OK);
    CHECK_RESULT(xxsql_commit(db), XXSQL_OK);
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 1));
    CHECK_RESULT(xxsql_commit(db), XXSQL_ERROR);
    CHECK(xxsql_native_error(db) != 0);
    CHECK(xxsql_error(db) != NULL && *xxsql_error(db) != '\0');
    CHECK_RESULT(xxsql_prepare(db, "SELEC value FROM entries", &statement, NULL), XXSQL_ERROR);
    CHECK(statement == NULL);
    CHECK(xxsql_native_error(db) != 0);
    CHECK(strstr(xxsql_error(db), "syntax") != NULL);
    CHECK_RESULT(xxsql_prepare(db, "INSERT INTO entries VALUES(?1)", &statement, NULL), XXSQL_OK);
    CHECK_RESULT(xxsql_bind_int64(statement, 1, 1), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_CONSTRAINT);
    CHECK(xxsql_native_error(db) != 0);
    CHECK(strstr(xxsql_error(db), "UNIQUE") != NULL);
    (void)xxsql_reset(statement);
    CHECK_RESULT(xxsql_bind_int64(statement, 1, 2), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    statement = NULL;
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 2));
    CHECK_RESULT(xxsql_exec(db, "SELECT * FROM missing_table"), XXSQL_ERROR);
    CHECK(xxsql_native_error(db) != 0);
    CHECK_RESULT(xxsql_exec(db, ""), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "-- only a comment\n /* and another */"), XXSQL_OK);
    success = 1;
cleanup:
    if (statement != NULL) (void)xxsql_finalize(statement);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static int test_guards_close_and_tail(void)
{
    static const char sql[] =
        "-- first\n SELECT 1 AS one; /* middle */ SELECT 2 AS two; -- trailing\n";
    xxsql_db *db = NULL;
    xxsql_stmt *statement = NULL;
    const char *cursor = sql;
    const char *tail = NULL;
    size_t length = 99;
    int count = 0;
    int success = 0;
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    CHECK_RESULT(xxsql_prepare(db, "SELECT ?1 AS value", &statement, NULL), XXSQL_OK);
    CHECK(xxsql_column_count(statement) == 1);
    CHECK(strcmp(xxsql_column_name(statement, 0), "value") == 0);
    CHECK(xxsql_column_name(statement, -1) == NULL);
    CHECK(xxsql_column_name(statement, 1) == NULL);
    CHECK(xxsql_native_error(db) != 0);
    CHECK(xxsql_column_type(statement, 0) == XXSQL_NULL);
    CHECK(xxsql_column_int64(statement, 0) == 0);
    CHECK(xxsql_column_double(statement, 0) == 0.0);
    CHECK(xxsql_column_text(statement, 0, &length) == NULL && length == 0);
    length = 99;
    CHECK(xxsql_column_blob(statement, 0, &length) == NULL && length == 0);
    CHECK_RESULT(xxsql_bind_null(statement, 0), XXSQL_RANGE);
    CHECK_RESULT(xxsql_bind_int64(statement, -1, 0), XXSQL_RANGE);
    CHECK_RESULT(xxsql_bind_double(statement, 2, 0), XXSQL_RANGE);
    CHECK_RESULT(xxsql_bind_text(statement, 2, "", 0), XXSQL_RANGE);
    CHECK_RESULT(xxsql_bind_blob(statement, 2, NULL, 0), XXSQL_RANGE);
    CHECK_RESULT(xxsql_bind_text(statement, 1, NULL, 1), XXSQL_INVALID);
    CHECK_RESULT(xxsql_bind_blob(statement, 1, NULL, 1), XXSQL_INVALID);
    CHECK_RESULT(xxsql_bind_text(statement, 1, "x", SIZE_MAX), XXSQL_RANGE);
    CHECK_RESULT(xxsql_bind_blob(statement, 1, "x", SIZE_MAX), XXSQL_RANGE);
    CHECK_RESULT(xxsql_bind_int64(statement, 1, 7), XXSQL_OK);
    CHECK_RESULT(close_database(&db), XXSQL_BUSY);
    CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
    CHECK(xxsql_column_int64(statement, 0) == 7);
    CHECK(xxsql_column_type(statement, 1) == XXSQL_NULL);
    CHECK(xxsql_column_int64(statement, -1) == 0);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    CHECK(xxsql_column_int64(statement, 0) == 0);
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    statement = NULL;
    CHECK_RESULT(xxsql_exec(db, "SELECT 10; SELECT 20; -- discarded rows"), XXSQL_OK);
    while (*cursor != '\0') {
        CHECK_RESULT(xxsql_prepare(db, cursor, &statement, &tail), XXSQL_OK);
        CHECK(tail != NULL && tail > cursor);
        cursor = tail;
        if (statement != NULL) {
            ++count;
            CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
            CHECK(xxsql_column_int64(statement, 0) == count);
            CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
            CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
            statement = NULL;
        }
    }
    CHECK(count == 2);
    CHECK_RESULT(xxsql_prepare(db, "", &statement, &tail), XXSQL_OK);
    CHECK(statement == NULL && tail != NULL && *tail == '\0');
    CHECK_RESULT(close_database(&db), XXSQL_OK);
    db = NULL;
    success = 1;
cleanup:
    if (statement != NULL) (void)xxsql_finalize(statement);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static int temporary_database(char *path, size_t capacity)
{
#if defined(_WIN32)
    char directory[MAX_PATH];
    char ansi_path[MAX_PATH];
    wchar_t wide_path[MAX_PATH];
    DWORD count = GetTempPathA(MAX_PATH, directory);
    int wide_count;
    if (count == 0 || count >= MAX_PATH ||
        GetTempFileNameA(directory, "xxs", 0, ansi_path) == 0) return 0;
    wide_count = MultiByteToWideChar(CP_ACP, 0, ansi_path, -1, wide_path, MAX_PATH);
    if (wide_count == 0 || capacity > INT_MAX ||
        WideCharToMultiByte(CP_UTF8, 0, wide_path, -1, path, (int)capacity,
                            NULL, NULL) == 0) {
        (void)DeleteFileA(ansi_path);
        return 0;
    }
    return 1;
#else
    static const char pattern[] = "/tmp/xxsql-tests-XXXXXX";
    int descriptor;
    if (capacity < sizeof(pattern)) return 0;
    memcpy(path, pattern, sizeof(pattern));
    descriptor = mkstemp(path);
    if (descriptor < 0) return 0;
    if (close(descriptor) != 0) {
        (void)remove(path);
        return 0;
    }
    return 1;
#endif
}

static void remove_database(const char *path)
{
#if defined(_WIN32)
    wchar_t wide_path[MAX_PATH];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide_path, MAX_PATH) != 0) {
        (void)DeleteFileW(wide_path);
    }
#else
    (void)remove(path);
#endif
}

static int test_file_database(void)
{
    char path[4096] = {0};
    xxsql_db *db = NULL;
    int success = 0;
    CHECK(temporary_database(path, sizeof(path)));
    CHECK_RESULT(xxsql_open(path, XXSQL_OPEN_READWRITE | XXSQL_OPEN_CREATE, &db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db,
        "CREATE TABLE persisted(value INTEGER); INSERT INTO persisted VALUES(12345)"), XXSQL_OK);
    CHECK_RESULT(close_database(&db), XXSQL_OK);
    db = NULL;
    CHECK_RESULT(xxsql_open(path, XXSQL_OPEN_READONLY, &db), XXSQL_OK);
    CHECK(query_integer(db, "SELECT value FROM persisted", 12345));
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO persisted VALUES(2)"), XXSQL_READONLY);
    CHECK(xxsql_native_error(db) != 0);
    CHECK_RESULT(close_database(&db), XXSQL_OK);
    db = NULL;
    CHECK_RESULT(xxsql_open(path, XXSQL_OPEN_READWRITE, &db), XXSQL_OK);
    CHECK(query_integer(db, "SELECT count(*) FROM persisted", 1));
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO persisted VALUES(2)"), XXSQL_OK);
    CHECK(query_integer(db, "SELECT count(*) FROM persisted", 2));
    success = 1;
cleanup:
    if (db != NULL) (void)xxsql_close(db);
    if (*path != '\0') remove_database(path);
    return success;
}

typedef struct progress_probe {
    const char *cancel_status;
    uint64_t cancel_current;
    unsigned calls;
    unsigned cancel_after_calls;
    unsigned stages;
    unsigned cancellation_requests;
    int cancel_any;
    int cancel_when_idle;
    int invalid_progress;
    int saw_latched_stop;
    uint64_t previous[XX_PD_LEVELS];
    int active[XX_PD_LEVELS];
} progress_probe;

static int observe_progress(const struct xx_pd_struct *pd, void *user_data)
{
    progress_probe *probe = (progress_probe *)user_data;
    int request = probe->cancel_any;
    int own_level_active = 0;
    int i;
    ++probe->calls;
    if (pd->is_stop) probe->saw_latched_stop = 1;
    for (i = 0; i < XX_PD_LEVELS; ++i) {
        const xx_pd_record *record = &pd->records[i];
        unsigned stage = 0;
        if (!record->is_busy) {
            probe->active[i] = 0;
            continue;
        }
        if (strcmp(record->status, "Executing SQL") == 0) stage = 1;
        if (strcmp(record->status, "Preparing SQL") == 0) stage = 2;
        if (strcmp(record->status, "Stepping SQL") == 0) stage = 4;
        if (stage == 0) continue; /* Caller-owned nesting level. */
        own_level_active = 1;
        probe->stages |= stage;
        if (record->total != 0 ||
            (probe->active[i] && record->current < probe->previous[i]))
            probe->invalid_progress = 1;
        probe->active[i] = 1;
        probe->previous[i] = record->current;
        if (probe->cancel_status != NULL &&
            strcmp(record->status, probe->cancel_status) == 0 &&
            record->current >= probe->cancel_current)
            request = 1;
    }
    if ((probe->cancel_after_calls != 0 && probe->calls >= probe->cancel_after_calls) ||
        (probe->cancel_when_idle && probe->stages != 0 && !own_level_active))
        request = 1;
    if (request && probe->cancellation_requests == 0) {
        ++probe->cancellation_requests;
        return 1; /* One request must remain latched by xxsql. */
    }
    return 0;
}

static int progress_levels_free(const xx_pd_struct *pd, int first)
{
    int i;
    for (i = first; i < XX_PD_LEVELS; ++i)
        if (pd->records[i].is_busy) return 0;
    return 1;
}

static int test_pd_progress_and_errors(void)
{
    xxsql_db *db = NULL;
    xxsql_stmt *statement = NULL;
    xx_pd_struct pd = {0};
    xx_pd_record owner;
    progress_probe probe = {0};
    int owner_data = 42;
    int success = 0;
    pd.records[0].is_busy = true;
    pd.records[0].current = 7;
    pd.records[0].total = 10;
    memcpy(pd.records[0].status, "Caller work", sizeof("Caller work"));
    memcpy(&owner, &pd.records[0], sizeof(owner));
    pd.user_data = &owner_data;
    pd.last_error = 123;
    memcpy(pd.error_string, "stale error", sizeof("stale error"));
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    CHECK_RESULT(xxsql_set_progress(db, &pd, observe_progress, &probe), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "CREATE TABLE entries(value INTEGER UNIQUE)"), XXSQL_OK);
    CHECK(pd.last_error == 0 && pd.error_string[0] == '\0');
    CHECK(query_integer(db, "SELECT 42", 42));
    CHECK(probe.calls > 0 && probe.stages == 7 && !probe.invalid_progress);
    CHECK(memcmp(&pd.records[0], &owner, sizeof(owner)) == 0);
    CHECK(pd.user_data == &owner_data && progress_levels_free(&pd, 1));
    CHECK_RESULT(xxsql_exec(db, "CREATE TABLE entries(value INTEGER)"), XXSQL_ERROR);
    CHECK(pd.last_error == XXSQL_ERROR && pd.error_string[0] != '\0');
    CHECK_RESULT(xxsql_exec(db, "SELECT 1"), XXSQL_OK);
    CHECK(pd.last_error == 0 && pd.error_string[0] == '\0');
    CHECK_RESULT(xxsql_prepare(db, "SELEC 1", &statement, NULL), XXSQL_ERROR);
    CHECK(statement == NULL && pd.last_error == XXSQL_ERROR);
    CHECK_RESULT(xxsql_prepare(db, "INSERT INTO entries VALUES(?1)", &statement, NULL), XXSQL_OK);
    CHECK(pd.last_error == 0 && pd.error_string[0] == '\0');
    CHECK_RESULT(xxsql_bind_int64(statement, 2, 1), XXSQL_RANGE);
    CHECK(pd.last_error == XXSQL_RANGE && pd.error_string[0] != '\0');
    CHECK_RESULT(xxsql_bind_int64(statement, 1, 1), XXSQL_OK);
    CHECK(pd.last_error == 0);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    CHECK_RESULT(xxsql_reset(statement), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_CONSTRAINT);
    CHECK(pd.last_error == XXSQL_CONSTRAINT && strstr(pd.error_string, "UNIQUE") != NULL);
    CHECK_RESULT(xxsql_reset(statement), XXSQL_CONSTRAINT);
    CHECK_RESULT(xxsql_bind_int64(statement, 1, 2), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_DONE);
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    CHECK(pd.last_error == 0 && pd.error_string[0] == '\0');
    CHECK(memcmp(&pd.records[0], &owner, sizeof(owner)) == 0);
    CHECK(pd.user_data == &owner_data && progress_levels_free(&pd, 1));
    CHECK(!probe.invalid_progress);
    success = 1;
cleanup:
    if (db != NULL) (void)xxsql_set_progress(db, NULL, NULL, NULL);
    if (statement != NULL) (void)xxsql_finalize(statement);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static int test_pd_pre_cancel_and_cleanup(void)
{
    static const char blocked_sql[] = "SELECT 1; SELECT 2";
    xxsql_db *db = NULL;
    xxsql_stmt *statement = NULL;
    xxsql_stmt *blocked = NULL;
    const char *tail = NULL;
    xx_pd_struct pd = {0};
    progress_probe probe = {0};
    int success = 0;
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "CREATE TABLE entries(value INTEGER)"), XXSQL_OK);
    CHECK_RESULT(xxsql_prepare(db, "INSERT INTO entries VALUES(?1)", &statement, NULL), XXSQL_OK);
    pd.is_stop = true;
    CHECK_RESULT(xxsql_set_progress(db, &pd, NULL, NULL), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO entries VALUES(1)"), XXSQL_CANCELLED);
    CHECK(pd.last_error == XXSQL_CANCELLED && pd.error_string[0] != '\0');
    CHECK_RESULT(xxsql_prepare(db, blocked_sql, &blocked, &tail), XXSQL_CANCELLED);
    CHECK(blocked == NULL && tail == blocked_sql);
    CHECK_RESULT(xxsql_step(statement), XXSQL_CANCELLED);
    pd.is_stop = false;
    CHECK_RESULT(xxsql_step(statement), XXSQL_INVALID); /* Reset is required after cancellation. */
    pd.is_stop = true;
    CHECK_RESULT(xxsql_reset(statement), XXSQL_OK); /* The VM never ran. */
    CHECK_RESULT(xxsql_bind_int64(statement, 1, 9), XXSQL_OK);
    CHECK_RESULT(xxsql_clear_bindings(statement), XXSQL_OK);
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    CHECK(pd.is_stop && progress_levels_free(&pd, 0));
    pd.is_stop = false;
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 0));
    CHECK_RESULT(xxsql_begin(db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO entries VALUES(2)"), XXSQL_OK);
    pd.is_stop = true;
    CHECK_RESULT(xxsql_commit(db), XXSQL_CANCELLED);
    CHECK_RESULT(xxsql_rollback(db), XXSQL_OK); /* Cleanup remains available. */
    CHECK(pd.is_stop);
    pd.is_stop = false;
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 0));
    CHECK_RESULT(xxsql_prepare(db, "SELECT 42 AS value", &statement, NULL), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_ROW);
    pd.is_stop = true;
    CHECK(xxsql_column_int64(statement, 0) == 42);
    CHECK(xxsql_column_name(statement, 1) == NULL);
    CHECK(pd.last_error == XXSQL_RANGE && pd.error_string[0] != '\0');
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    CHECK(pd.is_stop && pd.last_error == 0);
    CHECK_RESULT(xxsql_set_progress(db, NULL, NULL, NULL), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO entries VALUES(3)"), XXSQL_OK);
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 1));
    pd.is_stop = false;
    CHECK_RESULT(xxsql_set_progress(db, &pd, NULL, NULL), XXSQL_OK);
    CHECK_RESULT(xxsql_begin(db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO entries VALUES(4)"), XXSQL_OK);
    probe.cancel_when_idle = 1;
    CHECK_RESULT(xxsql_set_progress(db, &pd, observe_progress, &probe), XXSQL_OK);
    CHECK_RESULT(xxsql_commit(db), XXSQL_OK); /* A late cleanup request cannot undo success. */
    CHECK(pd.is_stop && probe.cancellation_requests == 1);
    CHECK_RESULT(xxsql_set_progress(db, NULL, NULL, NULL), XXSQL_OK);
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 2));
    CHECK_RESULT(xxsql_set_progress(db, &pd, NULL, NULL), XXSQL_OK);
    CHECK_RESULT(close_database(&db), XXSQL_OK);
    success = 1;
cleanup:
    if (db != NULL) (void)xxsql_set_progress(db, NULL, NULL, NULL);
    if (blocked != NULL) (void)xxsql_finalize(blocked);
    if (statement != NULL) (void)xxsql_finalize(statement);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static const char long_query[] =
    "WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL SELECT x+1 FROM n WHERE x<100000000)"
    " SELECT sum(x) FROM n";

static int test_pd_vm_cancellation(void)
{
    xxsql_db *db = NULL;
    xxsql_stmt *statement = NULL;
    xx_pd_struct pd = {0};
    progress_probe probe = {0};
    int success = 0;
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    probe.cancel_status = "Stepping SQL";
    probe.cancel_current = 1;
    CHECK_RESULT(xxsql_set_progress(db, &pd, observe_progress, &probe), XXSQL_OK);
    CHECK_RESULT(xxsql_prepare(db, long_query, &statement, NULL), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_CANCELLED);
    CHECK(probe.cancellation_requests == 1 && pd.is_stop && probe.saw_latched_stop);
    CHECK(pd.last_error == XXSQL_CANCELLED && xxsql_native_error(db) != 0);
    CHECK(progress_levels_free(&pd, 0) && !probe.invalid_progress);
    CHECK_RESULT(xxsql_reset(statement), XXSQL_CANCELLED); /* SQLite's prior error. */
    CHECK_RESULT(finalize_statement(&statement), XXSQL_OK);
    pd.is_stop = false;
    probe.cancellation_requests = 0;
    CHECK_RESULT(xxsql_prepare(db, long_query, &statement, NULL), XXSQL_OK);
    CHECK_RESULT(xxsql_step(statement), XXSQL_CANCELLED);
    CHECK_RESULT(finalize_statement(&statement), XXSQL_CANCELLED);
    CHECK(pd.is_stop && progress_levels_free(&pd, 0));
    pd.is_stop = false;
    probe.cancel_status = NULL;
    CHECK(query_integer(db, "SELECT 6 * 7", 42));
    CHECK(pd.last_error == 0 && pd.error_string[0] == '\0');
    success = 1;
cleanup:
    if (db != NULL) (void)xxsql_set_progress(db, NULL, NULL, NULL);
    if (statement != NULL) (void)xxsql_finalize(statement);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static int test_pd_exec_transaction_semantics(void)
{
    xxsql_db *db = NULL;
    xx_pd_struct pd = {0};
    progress_probe probe = {0};
    int success = 0;
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db,
        "CREATE TABLE entries(value INTEGER); INSERT INTO entries VALUES(42)"), XXSQL_OK);
    CHECK_RESULT(xxsql_set_progress(db, &pd, observe_progress, &probe), XXSQL_OK);
    CHECK_RESULT(xxsql_begin(db), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO entries VALUES(7)"), XXSQL_OK);
    probe.cancel_status = "Executing SQL";
    probe.cancel_current = 1;
    CHECK_RESULT(xxsql_exec(db,
        "WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL SELECT x+1 FROM n WHERE x<100000000)"
        " INSERT INTO entries SELECT x FROM n"), XXSQL_CANCELLED);
    CHECK(pd.is_stop && probe.cancellation_requests == 1 && progress_levels_free(&pd, 0));
    pd.is_stop = false;
    probe.cancel_status = NULL;
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 1));
    /* An interrupted write rolls back its transaction, including the value 7. */
    probe.cancel_status = "Executing SQL";
    probe.cancellation_requests = 0;
    CHECK_RESULT(xxsql_exec(db,
        "INSERT INTO entries VALUES(11);"
        " WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL SELECT x+1 FROM n WHERE x<100000000)"
        " SELECT sum(x) FROM n"), XXSQL_CANCELLED);
    CHECK(pd.is_stop && probe.cancellation_requests == 1);
    pd.is_stop = false;
    probe.cancel_status = NULL;
    CHECK(query_integer(db, "SELECT count(*) FROM entries", 2));
    CHECK(query_integer(db, "SELECT count(*) FROM entries WHERE value=11", 1));
    /* Exec batches do not make previously completed statements atomic. */
    CHECK(!probe.invalid_progress);
    success = 1;
cleanup:
    if (db != NULL) (void)xxsql_set_progress(db, NULL, NULL, NULL);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static int test_pd_temporary_and_exhausted_levels(void)
{
    xxsql_db *db = NULL;
    xx_pd_struct pd = {0};
    xx_pd_record owners[XX_PD_LEVELS];
    progress_probe probe = {0};
    int i;
    int success = 0;
    CHECK_RESULT(xxsql_open(":memory:", 0, &db), XXSQL_OK);
    probe.cancel_status = "Executing SQL";
    CHECK_RESULT(xxsql_set_progress(db, NULL, observe_progress, &probe), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "CREATE TABLE cancelled(value INTEGER)"), XXSQL_CANCELLED);
    CHECK(probe.calls > 0 && probe.cancellation_requests == 1 && probe.saw_latched_stop);
    /* A callback-only operation gets fresh PD state after the cancelled one. */
    CHECK_RESULT(xxsql_exec(db, "CREATE TABLE cancelled(value INTEGER)"), XXSQL_OK);
    CHECK_RESULT(xxsql_set_progress(db, NULL, NULL, NULL), XXSQL_OK);
    memset(&probe, 0, sizeof(probe));
    for (i = 0; i < XX_PD_LEVELS; ++i) {
        pd.records[i].is_busy = true;
        pd.records[i].current = (uint64_t)(i + 1);
        pd.records[i].total = 20;
        memcpy(pd.records[i].status, "Caller work", sizeof("Caller work"));
    }
    memcpy(owners, pd.records, sizeof(owners));
    pd.user_data = owners;
    CHECK_RESULT(xxsql_set_progress(db, &pd, observe_progress, &probe), XXSQL_OK);
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO cancelled VALUES(1)"), XXSQL_OK);
    CHECK(memcmp(owners, pd.records, sizeof(owners)) == 0 && pd.user_data == owners);
    probe.cancel_any = 1;
    CHECK_RESULT(xxsql_exec(db, "INSERT INTO cancelled VALUES(2)"), XXSQL_CANCELLED);
    CHECK(pd.is_stop && probe.cancellation_requests == 1);
    CHECK(memcmp(owners, pd.records, sizeof(owners)) == 0 && pd.user_data == owners);
    pd.is_stop = false;
    probe.cancel_any = 0;
    CHECK(query_integer(db, "SELECT count(*) FROM cancelled", 1));
    CHECK(memcmp(owners, pd.records, sizeof(owners)) == 0);
    probe.cancellation_requests = 0;
    probe.cancel_after_calls = probe.calls + 10;
    CHECK_RESULT(xxsql_exec(db, long_query), XXSQL_CANCELLED);
    CHECK(pd.is_stop && probe.cancellation_requests == 1);
    CHECK(memcmp(owners, pd.records, sizeof(owners)) == 0);
    success = 1;
cleanup:
    if (db != NULL) (void)xxsql_set_progress(db, NULL, NULL, NULL);
    if (db != NULL) (void)xxsql_close(db);
    return success;
}

static void run_test(const char *name, int (*test)(void))
{
    if (test()) {
        printf("PASS %s\n", name);
    } else {
        fprintf(stderr, "FAIL %s\n", name);
        ++failures;
    }
}

int main(void)
{
    run_test("typed values and copied bindings", test_typed_values);
    run_test("bindings, reset, named parameters and injection", test_bindings_and_injection);
    run_test("transactions and native errors", test_transactions_and_errors);
    run_test("row guards, bounds, busy close and statement tails", test_guards_close_and_tail);
    run_test("file persistence and read-only access", test_file_database);
    run_test("PD nested progress, errors and reuse", test_pd_progress_and_errors);
    run_test("PD pre-cancellation and cleanup", test_pd_pre_cancel_and_cleanup);
    run_test("PD VM cancellation and statement reuse", test_pd_vm_cancellation);
    run_test("PD cancellation and SQLite transaction semantics", test_pd_exec_transaction_semantics);
    run_test("PD temporary state and exhausted nesting levels", test_pd_temporary_and_exhausted_levels);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

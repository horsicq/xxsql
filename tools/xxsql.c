/* Copyright (c) 2026 horsicq@gmail.com
 * SPDX-License-Identifier: MIT */
/* SPDX-License-Identifier: MIT */
#include <xxsql/xxsql.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#endif

static void usage(FILE *stream)
{
    fputs("Usage: xxsql DATABASE [SQL]\n"
          "Execute SQL against a SQLite database. Read SQL from standard input\n"
          "when SQL is omitted. Use :memory: for a temporary database.\n"
          "Results include tab-separated column names and rows; text control\n"
          "characters are escaped, NULL is NULL, and blobs are X'hex'.\n", stream);
}

static const char *result_name(xxsql_result result)
{
    switch (result) {
    case XXSQL_INVALID: return "invalid argument";
    case XXSQL_NOMEM: return "out of memory";
    case XXSQL_BUSY: return "database busy";
    case XXSQL_READONLY: return "database is read-only";
    case XXSQL_IO: return "I/O error";
    case XXSQL_CONSTRAINT: return "constraint violation";
    case XXSQL_RANGE: return "value out of range";
    default: return "SQL error";
    }
}

static void report_error(const char *action, xxsql_db *db, xxsql_result result)
{
    fprintf(stderr, "xxsql: %s: %s", action, result_name(result));
    if (db != NULL) {
        fprintf(stderr, " (%d): %s", xxsql_native_error(db), xxsql_error(db));
    }
    fputc('\n', stderr);
}

static char *read_stdin(void)
{
    size_t length = 0;
    size_t capacity = 4096;
    char *buffer = (char *)malloc(capacity);
    if (buffer == NULL) {
        fputs("xxsql: reading standard input: out of memory\n", stderr);
        return NULL;
    }
    for (;;) {
        size_t count;
        if (length == capacity - 1) {
            char *grown;
            if (capacity > SIZE_MAX / 2) {
                fputs("xxsql: standard input is too large\n", stderr);
                free(buffer);
                return NULL;
            }
            capacity *= 2;
            grown = (char *)realloc(buffer, capacity);
            if (grown == NULL) {
                fputs("xxsql: reading standard input: out of memory\n", stderr);
                free(buffer);
                return NULL;
            }
            buffer = grown;
        }
        count = fread(buffer + length, 1, capacity - length - 1, stdin);
        length += count;
        if (count == 0) {
            if (ferror(stdin)) {
                fputs("xxsql: cannot read standard input\n", stderr);
                free(buffer);
                return NULL;
            }
            break;
        }
    }
    if (memchr(buffer, '\0', length) != NULL) {
        fputs("xxsql: SQL input contains a NUL byte\n", stderr);
        free(buffer);
        return NULL;
    }
    buffer[length] = '\0';
    return buffer;
}

static void print_text(const char *text, size_t length)
{
    size_t index;
    for (index = 0; index < length; ++index) {
        switch ((unsigned char)text[index]) {
        case '\0': fputs("\\0", stdout); break;
        case '\t': fputs("\\t", stdout); break;
        case '\n': fputs("\\n", stdout); break;
        case '\r': fputs("\\r", stdout); break;
        case '\\': fputs("\\\\", stdout); break;
        default: fputc((unsigned char)text[index], stdout); break;
        }
    }
}

static int print_column(xxsql_db *db, xxsql_stmt *statement, int column)
{
    size_t length = 0;
    xxsql_type type = xxsql_column_type(statement, column);
    if (type == XXSQL_NULL) {
        fputs("NULL", stdout);
    } else if (type == XXSQL_BLOB) {
        const unsigned char *blob =
            (const unsigned char *)xxsql_column_blob(statement, column, &length);
        size_t index;
        if (blob == NULL && xxsql_native_error(db) != 0) {
            return 0;
        }
        fputs("X'", stdout);
        for (index = 0; index < length; ++index) {
            fprintf(stdout, "%02x", (unsigned)blob[index]);
        }
        fputc('\'', stdout);
    } else {
        const char *text = xxsql_column_text(statement, column, &length);
        if (text == NULL) return 0;
        print_text(text, length);
    }
    return 1;
}

static int execute(xxsql_db *db, const char *sql)
{
    const char *cursor = sql;
    while (*cursor != '\0') {
        const char *tail = NULL;
        xxsql_stmt *statement = NULL;
        xxsql_result result = xxsql_prepare(db, cursor, &statement, &tail);
        int columns;
        int column;
        if (result != XXSQL_OK) {
            report_error("prepare", db, result);
            return 0;
        }
        if (tail == NULL || tail <= cursor) {
            fputs("xxsql: prepare did not consume its SQL input\n", stderr);
            if (statement != NULL) {
                (void)xxsql_finalize(statement);
            }
            return 0;
        }
        cursor = tail;
        if (statement == NULL) {
            continue;
        }
        columns = xxsql_column_count(statement);
        for (column = 0; column < columns; ++column) {
            const char *name = xxsql_column_name(statement, column);
            if (column != 0) {
                fputc('\t', stdout);
            }
            if (name != NULL) {
                print_text(name, strlen(name));
            }
        }
        if (columns != 0) {
            fputc('\n', stdout);
        }
        while ((result = xxsql_step(statement)) == XXSQL_ROW) {
            for (column = 0; column < columns; ++column) {
                if (column != 0) {
                    fputc('\t', stdout);
                }
                if (!print_column(db, statement, column)) {
                    report_error("read column", db, XXSQL_NOMEM);
                    (void)xxsql_finalize(statement);
                    return 0;
                }
            }
            fputc('\n', stdout);
        }
        if (result != XXSQL_DONE) {
            report_error("execute", db, result);
            (void)xxsql_finalize(statement);
            return 0;
        }
        result = xxsql_finalize(statement);
        if (result != XXSQL_OK) {
            report_error("finalize", db, result);
            return 0;
        }
        if (ferror(stdout)) {
            fputs("xxsql: cannot write results\n", stderr);
            return 0;
        }
    }
    return 1;
}

static int run_cli(int argc, char **argv)
{
    xxsql_db *db = NULL;
    char *owned_sql = NULL;
    const char *sql;
    xxsql_result result;
    int success;
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 ||
                      strcmp(argv[1], "-h") == 0)) {
        usage(stdout);
        return EXIT_SUCCESS;
    }
    if (argc < 2 || argc > 3) {
        usage(stderr);
        return EXIT_FAILURE;
    }
    if (argc == 3) {
        sql = argv[2];
    } else {
        owned_sql = read_stdin();
        if (owned_sql == NULL) {
            return EXIT_FAILURE;
        }
        sql = owned_sql;
    }
    result = xxsql_open(argv[1], 0, &db);
    if (result != XXSQL_OK) {
        fprintf(stderr, "xxsql: cannot open '%s': %s\n", argv[1], result_name(result));
        free(owned_sql);
        return EXIT_FAILURE;
    }
    success = execute(db, sql);
    result = xxsql_close(db);
    if (result != XXSQL_OK) {
        report_error("close", db, result);
        success = 0;
    }
    free(owned_sql);
    if (fflush(stdout) == EOF) {
        fputs("xxsql: cannot flush results\n", stderr);
        success = 0;
    }
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}

#if defined(_WIN32)
int main(void)
{
    int argc = 0;
    int index;
    int exit_code = EXIT_FAILURE;
    wchar_t **wide_argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char **utf8_argv = NULL;
    if (wide_argv == NULL || argc < 1) {
        fputs("xxsql: cannot read command-line arguments\n", stderr);
        if (wide_argv != NULL) LocalFree(wide_argv);
        return EXIT_FAILURE;
    }
    utf8_argv = (char **)calloc((size_t)argc, sizeof(*utf8_argv));
    if (utf8_argv == NULL) {
        fputs("xxsql: converting command-line arguments: out of memory\n", stderr);
        LocalFree(wide_argv);
        return EXIT_FAILURE;
    }
    for (index = 0; index < argc; ++index) {
        int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            wide_argv[index], -1, NULL, 0, NULL, NULL);
        if (length == 0) {
            fputs("xxsql: command-line argument contains invalid Unicode\n", stderr);
            goto cleanup;
        }
        utf8_argv[index] = (char *)malloc((size_t)length);
        if (utf8_argv[index] == NULL) {
            fputs("xxsql: converting command-line arguments: out of memory\n", stderr);
            goto cleanup;
        }
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            wide_argv[index], -1, utf8_argv[index], length, NULL, NULL) == 0) {
            fputs("xxsql: cannot convert command-line argument to UTF-8\n", stderr);
            goto cleanup;
        }
    }
    exit_code = run_cli(argc, utf8_argv);
cleanup:
    for (index = 0; index < argc; ++index) free(utf8_argv[index]);
    free(utf8_argv);
    LocalFree(wide_argv);
    return exit_code;
}
#else
int main(int argc, char **argv)
{
    return run_cli(argc, argv);
}
#endif

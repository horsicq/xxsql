# xxsql

A C11 SQLite library and CLI using xxfclib. It supports file and memory
databases, prepared statements, and transactions. Use each connection and
its statements from one thread at a time.

Try `xxsql example.db "SELECT sqlite_version();"`. See the
[build instructions](docs/BUILD.md), [public API](include/xxsql/xxsql.h), and
[SQLite notes](SQLITE_UPSTREAM.md). License: [MIT](LICENSE).

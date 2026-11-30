# Building xxsql

Requires CMake 3.20+, a C11 compiler and the sibling `xxfclib` source tree.
SQLite is bundled; no system SQLite installation is needed by default.

Run from the `xxsql` directory:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The standalone build includes the `xxsql` CLI and tests.
Use `-DXXSQL_BUILD_SQLITE=OFF` to link a system SQLite 3.38+ installation.
Set `XXSQL_XXFCLIB_SOURCE_DIR` for a different xxfclib location.
Link CMake applications with `xxsql::xxsql`.

See the [README](../README.md) for usage.

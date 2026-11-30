include_guard(GLOBAL)

get_filename_component(_xxsql_sqlite_project "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(_xxsql_sqlite_source "${_xxsql_sqlite_project}/src/sqlite")
set(_xxsql_sqlite_generated "${_xxsql_sqlite_project}/generated/sqlite")

# Keep the upstream src directory pristine. Parser, opcode, pragma, keyword,
# public-header and compile-option outputs live in generated/sqlite instead.
# Test harnesses and Tcl bindings are deliberately absent from this list.
set(_xxsql_sqlite_core_sources
    alter.c analyze.c attach.c auth.c backup.c bitvec.c btmutex.c btree.c
    build.c callback.c carray.c complete.c date.c dbpage.c dbstat.c delete.c
    expr.c fault.c fkey.c func.c global.c hash.c insert.c json.c legacy.c
    loadext.c main.c malloc.c mem0.c mem1.c mem2.c mem3.c mem5.c memdb.c
    memjournal.c mutex.c mutex_noop.c mutex_unix.c mutex_w32.c notify.c
    os.c os_kv.c os_unix.c os_win.c pager.c pcache.c pcache1.c pragma.c
    prepare.c printf.c random.c resolve.c rowset.c select.c status.c table.c
    threads.c tokenize.c treeview.c trigger.c update.c upsert.c utf.c util.c
    vacuum.c vdbe.c vdbeapi.c vdbeaux.c vdbeblob.c vdbemem.c vdbesort.c
    vdbetrace.c vdbevtab.c vtab.c wal.c walker.c where.c wherecode.c
    whereexpr.c window.c
)
list(TRANSFORM _xxsql_sqlite_core_sources PREPEND "${_xxsql_sqlite_source}/")

add_library(xxsql_sqlite STATIC
    ${_xxsql_sqlite_core_sources}
    "${_xxsql_sqlite_generated}/parse.c"
    "${_xxsql_sqlite_generated}/opcodes.c"
    "${_xxsql_sqlite_generated}/ctime.c"
)
target_include_directories(xxsql_sqlite
    PUBLIC
        "$<BUILD_INTERFACE:${_xxsql_sqlite_generated}>"
        "$<INSTALL_INTERFACE:include>"
    PRIVATE "${_xxsql_sqlite_source}"
)
target_compile_definitions(xxsql_sqlite PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_OMIT_LOAD_EXTENSION=1
)
set_target_properties(xxsql_sqlite PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS OFF
    C_VISIBILITY_PRESET hidden
    POSITION_INDEPENDENT_CODE ON
)
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(xxsql_sqlite PUBLIC Threads::Threads m)
endif()

unset(_xxsql_sqlite_project)
unset(_xxsql_sqlite_source)
unset(_xxsql_sqlite_generated)
unset(_xxsql_sqlite_core_sources)

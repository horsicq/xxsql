# Build the existing allocation and PD implementation as a focused dependency.
# PD uses the string helper object, whose complete dependency closure includes
# buffered device I/O and runtime services. The full xxfclib target also embeds
# a separately configured, memory-only SQLite engine with global sqlite3_*
# symbols, so it cannot safely provide xxsql's SQLite implementation.
# Do not change a parent project's xxfclib options or reuse that full target.
set(XXSQL_XXFCLIB_TARGET xxsql::xxfclib_core)
get_filename_component(_xxsql_xxfc_source
    "${XXSQL_XXFCLIB_SOURCE_DIR}" ABSOLUTE
    BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(XXSQL_XXFCLIB_INCLUDE_DIR "${_xxsql_xxfc_source}/include")
if(TARGET xxsql::xxfclib_core)
    unset(_xxsql_xxfc_source)
    return()
endif()

if(WIN32)
    set(_xxsql_xxfc_platform windows)
else()
    set(_xxsql_xxfc_platform posix)
endif()

# Keep the upstream translation units intact, including all dependencies of
# xx_string.c, rather than relying on optimized builds to discard unused code.
# The archive's object boundaries also match a parent xxfclib archive, so the
# linker can select one copy of each helper when both libraries are present.
set(_xxsql_xxfc_sources
    src/data/xx_pd.c
    src/data/xx_data_io.c
    src/data/xx_data_raw.c
    src/data/platforms/xx_data_sse2.c
    src/data/platforms/xx_data_avx2.c
    src/data/platforms/xx_data_neon.c
    src/global/xx_global.c
    src/global/platforms/xx_global_cpu.c
    src/global/platforms/xx_global_${_xxsql_xxfc_platform}.c
    src/io/xx_io.c
    src/io/xx_io_buffer.c
    src/io/xx_io_file.c
    src/io/xx_io_mem.c
    src/io/xx_io_memory_only.c
    src/io/xx_io_sub.c
    src/io/platforms/xx_io_${_xxsql_xxfc_platform}.c
    src/memory/xx_memory.c
    src/memory/xx_memory_rt.c
    src/memory/platforms/xx_memory_sse2.c
    src/memory/platforms/xx_memory_avx2.c
    src/memory/platforms/xx_memory_neon.c
    src/memory/platforms/xx_memory_${_xxsql_xxfc_platform}.c
    src/rt/xx_rt.c
    src/sort/xx_sort.c
    src/sort/platforms/xx_sort_sse2.c
    src/sort/platforms/xx_sort_avx2.c
    src/sort/platforms/xx_sort_neon.c
    src/rt/platforms/xx_rt_${_xxsql_xxfc_platform}.c
    src/sort/platforms/xx_sort_${_xxsql_xxfc_platform}.c
    src/strings/xx_string.c
    src/strings/platforms/xx_string_${_xxsql_xxfc_platform}.c)
# xx_string.c (xx_str_bytes_count_to_string) and the Win32 formatter use
# xxfclib's own decimal and math implementation on every platform.
list(APPEND _xxsql_xxfc_sources src/rt/xx_rt_fp.c src/rt/xx_rt_math.c)
list(TRANSFORM _xxsql_xxfc_sources PREPEND "${_xxsql_xxfc_source}/")
foreach(_xxsql_xxfc_file IN LISTS _xxsql_xxfc_sources)
    if(NOT EXISTS "${_xxsql_xxfc_file}")
        message(FATAL_ERROR
            "xxsql requires xxfclib PD dependency sources; missing ${_xxsql_xxfc_file}. "
            "Set XXSQL_XXFCLIB_SOURCE_DIR to the xxfclib source directory.")
    endif()
endforeach()
foreach(_xxsql_xxfc_header IN ITEMS data/xx_pd.h memory/xx_memory.h global/xx_global.h)
    if(NOT EXISTS "${XXSQL_XXFCLIB_INCLUDE_DIR}/xxfclib/${_xxsql_xxfc_header}")
        message(FATAL_ERROR
            "xxsql requires xxfclib/${_xxsql_xxfc_header} under XXSQL_XXFCLIB_SOURCE_DIR")
    endif()
endforeach()

add_library(xxsql_xxfclib STATIC ${_xxsql_xxfc_sources})
add_library(xxsql::xxfclib_core ALIAS xxsql_xxfclib)
target_include_directories(xxsql_xxfclib PUBLIC
    $<BUILD_INTERFACE:${XXSQL_XXFCLIB_INCLUDE_DIR}>)
target_compile_definitions(xxsql_xxfclib PUBLIC XXFC_STATIC)
target_compile_features(xxsql_xxfclib PUBLIC c_std_11)
set_target_properties(xxsql_xxfclib PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden)

if(WIN32)
    target_link_libraries(xxsql_xxfclib PUBLIC kernel32)
else()
    target_link_libraries(xxsql_xxfclib PRIVATE m)
    target_compile_definitions(xxsql_xxfclib PRIVATE _POSIX_C_SOURCE=200809L)
    if(APPLE)
        # <sys/sysctl.h> and <mach/*.h> need the BSD types (u_int, ...) that
        # _POSIX_C_SOURCE alone hides on Darwin.
        target_compile_definitions(xxsql_xxfclib PRIVATE _DARWIN_C_SOURCE)
    endif()
endif()
if(MSVC)
    target_compile_definitions(xxsql_xxfclib PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(xxsql_xxfclib PRIVATE /W4 /utf-8)
else()
    target_compile_options(xxsql_xxfclib PRIVATE -Wall -Wextra -Wpedantic)
endif()

# SIMD flags apply only to the runtime-dispatched sorting translation units.
include("${_xxsql_xxfc_source}/cmake/xxfclib_sort_simd.cmake")
xxfclib_configure_sort_simd_sources("${_xxsql_xxfc_source}")

unset(_xxsql_xxfc_source)
unset(_xxsql_xxfc_platform)
unset(_xxsql_xxfc_sources)
unset(_xxsql_xxfc_file)
unset(_xxsql_xxfc_header)

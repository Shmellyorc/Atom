include(FetchContent)

function(atom_dependency name path digest)
    FetchContent_Declare(
        ${name}
        URL "https://codeload.github.com/${path}"
        URL_HASH "SHA256=${digest}"
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        SOURCE_SUBDIR atom-source-only
    )
    FetchContent_MakeAvailable(${name})
    set(${name}_SOURCE_DIR "${${name}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

atom_dependency(atom_bdwgc bdwgc/bdwgc/tar.gz/refs/tags/v8.2.12
    d09001f45dabf1c29a5df3e63020a4bab5ad4aad69137bb07100c717e2ecba0b)
function(atom_build_gc)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    set(build_cord OFF)
    set(enable_docs OFF)
    set(enable_gcj_support OFF)
    set(install_headers OFF)
    if(EMSCRIPTEN)
        set(enable_threads OFF)
        set(enable_emscripten_asyncify ON)
        set(enable_munmap OFF)
        set(enable_mmap OFF)
    endif()
    add_subdirectory("${atom_bdwgc_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/collector" EXCLUDE_FROM_ALL)
endfunction()
atom_build_gc()

atom_dependency(atom_utf8proc JuliaStrings/utf8proc/tar.gz/refs/tags/v2.12.0
    f564011d38b2888d583d510b08e69ffa15aa117155db1b9b49ef1dfe1fa25111)
add_library(atom_unicode STATIC "${atom_utf8proc_SOURCE_DIR}/utf8proc.c")
target_include_directories(atom_unicode PUBLIC "$<BUILD_INTERFACE:${atom_utf8proc_SOURCE_DIR}>")
target_compile_definitions(atom_unicode PUBLIC UTF8PROC_STATIC)

atom_dependency(atom_xxhash Cyan4973/xxHash/tar.gz/refs/tags/v0.8.4
    5738270935e7c3d38a79b3adf7c9692566ce7895a25f67de43ad52ab504acd32)
add_library(atom_hash STATIC "${atom_xxhash_SOURCE_DIR}/xxhash.c")
target_include_directories(atom_hash PUBLIC "$<BUILD_INTERFACE:${atom_xxhash_SOURCE_DIR}>")

if(ATOM_WITH_JSON OR ATOM_BUILD_LSP)
    atom_dependency(atom_yyjson ibireme/yyjson/tar.gz/refs/tags/0.13.0
        34e0f62a2bc11ab20d601e8ca1cc2b2079503aa45119a19133d89d19b94a0fae)
    add_library(atom_json STATIC "${atom_yyjson_SOURCE_DIR}/src/yyjson.c")
    target_include_directories(atom_json PUBLIC "$<BUILD_INTERFACE:${atom_yyjson_SOURCE_DIR}/src>")
endif()

if(ATOM_WITH_RANDOM)
    atom_dependency(atom_pcg imneme/pcg-c-basic/tar.gz/bc39cd76ac3d541e618606bcc6e1e5ba5e5e6aa3
        7b601dd023c9dd56d5ae07f3151dbe72c992f17636a6d2d0b0ee949aa28c52f9)
    add_library(atom_pcg STATIC "${atom_pcg_SOURCE_DIR}/pcg_basic.c")
    target_include_directories(atom_pcg PUBLIC "$<BUILD_INTERFACE:${atom_pcg_SOURCE_DIR}>")
endif()

if(ATOM_WITH_UV OR ATOM_BUILD_LSP OR (ATOM_BUILD_CLI AND ATOM_WITH_JSON))
    atom_dependency(atom_libuv libuv/libuv/tar.gz/refs/tags/v1.53.0
        279f3f67a24bb9921fe999ca6cd5e332fade8d515873ef9ba054b70e70a31d9e)
    function(atom_build_uv)
        set(BUILD_SHARED_LIBS OFF)
        set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
        set(LIBUV_BUILD_SHARED OFF)
        set(LIBUV_BUILD_TESTS OFF)
        set(LIBUV_BUILD_BENCH OFF)
        add_subdirectory("${atom_libuv_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/libuv" EXCLUDE_FROM_ALL)
    endfunction()
    atom_build_uv()
endif()

if(ATOM_WITH_FFI)
    include(cmake/Libffi.cmake)
endif()

if(ATOM_WITH_REGEX)
    atom_dependency(atom_pcre2 PCRE2Project/pcre2/tar.gz/refs/tags/pcre2-10.49
        69d04dcddcf9e038aeae8f58b0c07ee5e08abb835ee8daa2bd6acee433dc112c)
    function(atom_build_regex)
        set(BUILD_SHARED_LIBS OFF)
        set(PCRE2_BUILD_PCRE2_8 ON)
        set(PCRE2_BUILD_PCRE2_16 OFF)
        set(PCRE2_BUILD_PCRE2_32 OFF)
        set(PCRE2_BUILD_PCRE2GREP OFF)
        set(PCRE2_BUILD_TESTS OFF)
        set(PCRE2_SUPPORT_JIT OFF)
        set(PCRE2_STATIC_PIC ON)
        add_subdirectory("${atom_pcre2_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/pcre2" EXCLUDE_FROM_ALL)
    endfunction()
    atom_build_regex()
endif()

if(ATOM_WITH_JIT)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|aarch64)$")
        message(FATAL_ERROR "The MIR backend requires Linux x86-64 or Linux ARM64.")
    endif()
    atom_dependency(atom_mir vnmakarov/mir/tar.gz/refs/tags/v1.0.0
        fdc934db5c858ee9aa77c09e21a3ed19ddc243ae441eb4c9b08e79b203c34055)
    add_library(atom_mir STATIC "${atom_mir_SOURCE_DIR}/mir.c" "${atom_mir_SOURCE_DIR}/mir-gen.c")
    set_target_properties(atom_mir PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
    target_include_directories(atom_mir SYSTEM PUBLIC "$<BUILD_INTERFACE:${atom_mir_SOURCE_DIR}>")
    if(CMAKE_SYSTEM_PROCESSOR STREQUAL "aarch64")
        # MIR 1.0.0 stores the AArch64 hex parser's -1 sentinel in plain char.
        # The upstream correction is in cdcf4fbf136ae5ec430a74d6ff4e19947b194391.
        target_compile_options(atom_mir PRIVATE -fsigned-char)
    endif()
endif()

if(ATOM_WITH_HTTP)
    atom_dependency(atom_llhttp nodejs/llhttp/tar.gz/refs/tags/release/v9.5.0
        956d68fbe263eecd774aadc4e8880fdb380526f712745ab4ee1402d251a3b362)
    add_library(atom_llhttp STATIC
        "${atom_llhttp_SOURCE_DIR}/src/api.c"
        "${atom_llhttp_SOURCE_DIR}/src/http.c"
        "${atom_llhttp_SOURCE_DIR}/src/llhttp.c")
    target_include_directories(atom_llhttp PUBLIC "$<BUILD_INTERFACE:${atom_llhttp_SOURCE_DIR}/include>")
endif()

if(ATOM_WITH_ARCHIVE)
    atom_dependency(atom_miniz richgel999/miniz/tar.gz/refs/tags/3.1.2
        98468f8924934b723276680f85238b6c78bf1f8b49b4459cc9b7214a20e2e9fb)
    add_library(atom_miniz STATIC
        "${atom_miniz_SOURCE_DIR}/miniz.c"
        "${atom_miniz_SOURCE_DIR}/miniz_tdef.c"
        "${atom_miniz_SOURCE_DIR}/miniz_tinfl.c"
        "${atom_miniz_SOURCE_DIR}/miniz_zip.c")
    include(GenerateExportHeader)
    generate_export_header(atom_miniz BASE_NAME miniz EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/miniz_export.h")
    target_compile_definitions(atom_miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
    target_include_directories(atom_miniz PUBLIC "$<BUILD_INTERFACE:${atom_miniz_SOURCE_DIR}>"
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>")
endif()

if(ATOM_WITH_SQLITE)
    FetchContent_Declare(atom_sqlite
        URL "https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip"
        URL_HASH SHA256=0a9c8e34352dad46006aa82836d5383bff9dc6bc9ce5a60553c05aa30e6ad1f9
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE SOURCE_SUBDIR atom-source-only)
    FetchContent_MakeAvailable(atom_sqlite)
    add_library(atom_sqlite STATIC "${atom_sqlite_SOURCE_DIR}/sqlite3.c")
    target_include_directories(atom_sqlite PUBLIC "$<BUILD_INTERFACE:${atom_sqlite_SOURCE_DIR}>")
    target_compile_definitions(atom_sqlite PRIVATE SQLITE_THREADSAFE=2 SQLITE_OMIT_LOAD_EXTENSION SQLITE_TEMP_STORE=3)
    if(NOT WIN32)
        find_package(Threads REQUIRED)
        target_link_libraries(atom_sqlite PRIVATE Threads::Threads)
    endif()
endif()

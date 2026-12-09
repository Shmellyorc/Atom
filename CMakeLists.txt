cmake_minimum_required(VERSION 3.25)
project(Atom VERSION 0.3.2 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CheckCSourceCompiles)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# The VM uses the same handlers with a standard switch when these extensions are unavailable.
check_c_source_compiles([=[
int main(int argc, char **argv)
{
    (void)argv;
    __extension__ static const void *const targets[] = { &&zero, &&nonzero };
    __asm__ __volatile__("" : : "i" (__LINE__));
    __extension__ ({ goto *targets[argc != 0]; });
zero:
    return 0;
nonzero:
    return 1;
}
]=] ATOM_COMPUTED_GOTO)

option(ATOM_WITH_JIT "Build MIR native code generation" OFF)
option(ATOM_WITH_ARCHIVE "Build the optional archive module" ON)
option(ATOM_WITH_SQLITE "Build the optional SQLite module" OFF)
option(ATOM_WITH_JSON "Build the optional JSON module" ON)
option(ATOM_WITH_REGEX "Build optional Unicode regular expressions" ON)
option(ATOM_WITH_RANDOM "Build deterministic random support" ON)
option(ATOM_WITH_UV "Build libuv-backed time and OS modules" ON)
set(atom_ffi_default OFF)
if((UNIX OR MINGW) AND NOT CMAKE_CROSSCOMPILING)
    set(atom_ffi_default ON)
endif()
option(ATOM_WITH_FFI "Build native interoperability" ${atom_ffi_default})
set(atom_transport_default OFF)
if((UNIX OR MINGW) AND NOT CMAKE_CROSSCOMPILING)
    set(atom_transport_default ON)
endif()
option(ATOM_WITH_TLS "Build OpenSSL-backed cryptography and TLS" ${atom_transport_default})
set(atom_http_default OFF)
if(ATOM_WITH_TLS AND ATOM_WITH_UV)
    set(atom_http_default ON)
endif()
option(ATOM_WITH_HTTP "Build the HTTP client and server" ${atom_http_default})
if(WIN32)
    set(atom_openssl_dir "C:/ProgramData/Atom/ssl")
else()
    set(atom_openssl_dir "/etc/ssl")
endif()
set(ATOM_OPENSSL_DIR "${atom_openssl_dir}" CACHE STRING "Target OpenSSL configuration directory")
if(ATOM_WITH_HTTP AND (NOT ATOM_WITH_TLS OR NOT ATOM_WITH_UV))
    message(FATAL_ERROR "ATOM_WITH_HTTP requires ATOM_WITH_TLS and ATOM_WITH_UV.")
endif()
option(ATOM_BUILD_SHARED "Build the shared embedding library" ON)
option(ATOM_BUILD_CLI "Build the Atom command-line tools" ON)
option(ATOM_BUILD_LSP "Build the Atom language server" ${ATOM_BUILD_CLI})
if(EMSCRIPTEN)
    include(cmake/WebAssembly.cmake)
endif()
set(atom_external_root "${CMAKE_CURRENT_BINARY_DIR}")
if(MINGW AND (ATOM_WITH_FFI OR ATOM_WITH_TLS))
    include(cmake/MinGW.cmake)
endif()
include(cmake/Dependencies.cmake)
if(ATOM_WITH_TLS)
    include(cmake/Transport.cmake)
endif()

set(atom_dependencies gc atom_unicode atom_hash)
if(NOT WIN32)
    list(APPEND atom_dependencies m)
endif()
set(atom_sources
    src/api/embedding.c
    src/aot/emit.c
    src/aot/modules.c
    src/aot/partition.c
    src/aot/range.c
    src/bytecode/codec.c
    src/bytecode/disassemble.c
    src/bytecode/native_flow.c
    src/bytecode/plan.c
    src/bytecode/native_range.c
    src/bytecode/validate.c
    src/common/files.c
    src/common/heap.c
    src/common/memory.c
    src/common/name_index.c
    src/common/number.c
    src/common/package.c
    src/common/unicode.c
    src/compiler/compiler.c
    src/compiler/expression.c
    src/compiler/resolve.c
    src/compiler/statement.c
    src/lexer/lexer.c
    src/packed/layout.c
    src/packed/packed.c
    src/packed/scalar.c
    src/parser/expression.c
    src/parser/literal.c
    src/parser/parser.c
    src/runtime/access.c
    src/runtime/arithmetic.c
    src/runtime/convert.c
    src/runtime/table.c
    src/runtime/value.c
    src/stdlib/bytes.c
    src/stdlib/binary.c
    src/stdlib/collection.c
    src/stdlib/core.c
    src/stdlib/encoding.c
    src/stdlib/math.c
    src/stdlib/modules.c
    src/stdlib/registry.c
    src/stdlib/runtime.c
    src/stdlib/resource.c
    src/stdlib/text.c
    src/tooling/format.c
    src/task/coroutine.c
    src/stdlib/task.c
    src/vm/call.c
    src/vm/collections.c
    src/vm/diagnostic.c
    src/vm/execute.c
    src/vm/method.c
    src/vm/module.c
    src/vm/record.c
    src/vm/stack.c
)
if(WIN32)
    list(APPEND atom_sources src/common/windows_entry.c)
    list(APPEND atom_dependencies shell32)
endif()
if(ATOM_WITH_JSON)
    list(APPEND atom_dependencies atom_json)
    list(APPEND atom_sources src/stdlib/json.c)
endif()

if(ATOM_WITH_REGEX)
    list(APPEND atom_dependencies pcre2-8-static)
endif()
if(ATOM_WITH_RANDOM)
    list(APPEND atom_dependencies atom_pcg)
    list(APPEND atom_sources src/stdlib/random.c)
endif()
if(ATOM_WITH_UV)
    list(APPEND atom_dependencies uv_a)
    list(APPEND atom_sources src/task/channel.c src/task/transfer.c src/task/worker.c
        src/net/io.c src/net/loop.c src/net/module.c src/net/socket.c src/stdlib/time.c src/stdlib/file.c src/stdlib/filesystem.c src/stdlib/os.c src/stdlib/path.c src/stdlib/process.c)
endif()
if(ATOM_WITH_FFI)
    list(APPEND atom_dependencies "$<BUILD_INTERFACE:atom_ffi>" "$<INSTALL_INTERFACE:Atom::FFI>" ${CMAKE_DL_LIBS})
    list(APPEND atom_sources src/ffi/call.c src/ffi/callback.c src/ffi/extension.c
        src/ffi/library.c src/ffi/loader.c src/ffi/pointer.c src/ffi/signature.c)
endif()

if(ATOM_WITH_JIT)
    list(APPEND atom_dependencies atom_mir)
    list(APPEND atom_sources src/jit/jit.c src/jit/emit.c src/jit/range.c)
endif()

if(ATOM_WITH_HTTP)
    list(APPEND atom_sources src/http/common.c src/http/client.c src/http/server.c)
    list(APPEND atom_dependencies atom_llhttp "$<BUILD_INTERFACE:atom_curl>" "$<INSTALL_INTERFACE:Atom::Curl>")
endif()
if(ATOM_WITH_TLS)
    list(APPEND atom_sources src/crypto/crypto.c src/crypto/aead.c)
    if(ATOM_WITH_UV)
        list(APPEND atom_sources src/net/tls.c)
    endif()
    list(APPEND atom_dependencies "$<BUILD_INTERFACE:atom_ssl>" "$<INSTALL_INTERFACE:Atom::SSL>"
        "$<BUILD_INTERFACE:atom_crypto>" "$<INSTALL_INTERFACE:Atom::Crypto>" ${CMAKE_DL_LIBS})
endif()

if(ATOM_WITH_ARCHIVE)
    list(APPEND atom_dependencies atom_miniz)
    list(APPEND atom_sources src/stdlib/archive.c)
endif()
if(ATOM_WITH_SQLITE)
    list(APPEND atom_dependencies atom_sqlite)
    list(APPEND atom_sources src/stdlib/sqlite.c)
endif()

set(atom_feature_definitions
        $<$<BOOL:${ATOM_WITH_JSON}>:ATOM_WITH_JSON>
        $<$<BOOL:${ATOM_WITH_ARCHIVE}>:ATOM_WITH_ARCHIVE>
        $<$<BOOL:${ATOM_WITH_SQLITE}>:ATOM_WITH_SQLITE>
        $<$<BOOL:${ATOM_WITH_JIT}>:ATOM_WITH_JIT>
        $<$<BOOL:${ATOM_WITH_RANDOM}>:ATOM_WITH_RANDOM>
        $<$<BOOL:${ATOM_WITH_REGEX}>:ATOM_WITH_REGEX>
        $<$<BOOL:${ATOM_WITH_UV}>:ATOM_WITH_UV>
        $<$<BOOL:${ATOM_WITH_TLS}>:ATOM_WITH_TLS>
        $<$<BOOL:${ATOM_WITH_HTTP}>:ATOM_WITH_HTTP>
        $<$<BOOL:${ATOM_WITH_FFI}>:ATOM_WITH_FFI>)

function(atom_library target kind)
    add_library(${target} ${kind} ${atom_sources})
    # Compile against the bundled dependency headers even when CPATH has other versions.
    set_property(TARGET ${target} PROPERTY NO_SYSTEM_FROM_IMPORTED TRUE)
    target_include_directories(${target} PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
        PRIVATE src)
    target_link_libraries(${target} PRIVATE ${atom_dependencies})
    target_compile_definitions(${target} PRIVATE $<$<NOT:$<PLATFORM_ID:Emscripten>>:GC_THREADS>
        $<$<BOOL:${ATOM_COMPUTED_GOTO}>:ATOM_COMPUTED_GOTO>
        $<$<PLATFORM_ID:Linux,Emscripten>:_GNU_SOURCE>
        $<$<PLATFORM_ID:Darwin>:_DARWIN_C_SOURCE>
        ${atom_feature_definitions})
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    set_target_properties(${target} PROPERTIES C_VISIBILITY_PRESET hidden)
endfunction()

atom_library(atom_static STATIC)
if((CMAKE_SYSTEM_NAME STREQUAL "Linux" OR MINGW) AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(atom_static PRIVATE -ffunction-sections -fdata-sections)
endif()
add_library(Atom::Static ALIAS atom_static)
set_target_properties(atom_static PROPERTIES OUTPUT_NAME atom EXPORT_NAME Static)

if(EMSCRIPTEN)
    atom_add_web_runtime()
endif()

if(ATOM_BUILD_SHARED)
    atom_library(atom_shared SHARED)
    add_library(Atom::Shared ALIAS atom_shared)
    target_compile_definitions(atom_shared PUBLIC ATOM_SHARED PRIVATE ATOM_EXPORTS)
    set_target_properties(atom_shared PROPERTIES
        OUTPUT_NAME atom EXPORT_NAME Shared VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
    if(WIN32)
        set_target_properties(atom_shared PROPERTIES ARCHIVE_OUTPUT_NAME atom-import)
        if(MINGW)
            target_link_options(atom_shared PRIVATE -static)
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(atom_shared PRIVATE "LINKER:--exclude-libs,ALL")
    endif()
    install(TARGETS atom_shared EXPORT AtomTargets)
endif()

if(ATOM_BUILD_CLI)
    add_library(atom_cli OBJECT cli/main.c cli/diagnostic.c cli/files.c cli/repl.c cli/project.c cli/package.c)
    target_include_directories(atom_cli PRIVATE src)
    target_link_libraries(atom_cli PRIVATE Atom::Static)
    target_compile_definitions(atom_cli PRIVATE $<$<BOOL:${ATOM_WITH_JIT}>:ATOM_WITH_JIT>)
    if(ATOM_WITH_JSON)
        target_sources(atom_cli PRIVATE cli/debug.c cli/debug_input.c cli/debug_output.c cli/debug_watch.c)
        target_link_libraries(atom_cli PRIVATE atom_json gc uv_a)
        target_compile_definitions(atom_cli PRIVATE ATOM_CLI_DEBUG)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR WIN32)
        target_sources(atom_cli PRIVATE cli/publish.c)
        target_compile_definitions(atom_cli PRIVATE ATOM_CLI_PUBLISH)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR APPLE OR MINGW)
        target_sources(atom_cli PRIVATE cli/build.c cli/compiler.c)
        target_compile_definitions(atom_cli PRIVATE ATOM_CLI_NATIVE)
        include(cmake/NativePaths.cmake)
    endif()
    if(MSVC)
        target_compile_options(atom_cli PRIVATE /W4)
    else()
        target_compile_options(atom_cli PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(NOT WIN32)
        target_compile_definitions(atom_cli PRIVATE _XOPEN_SOURCE=700)
    endif()
    add_executable(atom)
    add_executable(atomc)
    foreach(tool atom atomc)
        target_link_libraries(${tool} PRIVATE atom_cli Atom::Static)
        if(MINGW)
            target_link_options(${tool} PRIVATE -static)
        endif()
    endforeach()
    install(TARGETS atom atomc)
endif()

if(ATOM_BUILD_LSP)
    add_executable(atomls
        src/lsp/server.c src/lsp/protocol.c src/lsp/workspace.c src/lsp/text.c
        src/lsp/analysis.c src/lsp/inference.c src/lsp/metadata.c
        src/lsp/intelligence.c src/lsp/navigation.c src/lsp/presentation.c src/lsp/diagnostics.c
        src/lexer/lexer.c src/parser/parser.c src/parser/expression.c src/parser/literal.c
        src/compiler/resolve.c src/tooling/format.c src/vm/diagnostic.c
        src/common/files.c src/common/memory.c src/common/heap.c src/common/number.c
        src/common/unicode.c src/runtime/value.c src/runtime/table.c cli/project.c)
    target_include_directories(atomls PRIVATE include src cli)
    set_property(TARGET atomls PROPERTY NO_SYSTEM_FROM_IMPORTED TRUE)
    target_compile_definitions(atomls PRIVATE GC_THREADS ${atom_feature_definitions}
        $<$<PLATFORM_ID:Linux>:_GNU_SOURCE> $<$<PLATFORM_ID:Darwin>:_DARWIN_C_SOURCE>)
    target_link_libraries(atomls PRIVATE gc atom_unicode atom_hash atom_json uv_a)
    if(WIN32)
        target_sources(atomls PRIVATE src/common/windows_entry.c)
        target_link_libraries(atomls PRIVATE shell32)
    else()
        target_link_libraries(atomls PRIVATE m)
    endif()
    if(MINGW)
        target_link_options(atomls PRIVATE -static)
    endif()
    if(MSVC)
        target_compile_options(atomls PRIVATE /W4)
    else()
        target_compile_options(atomls PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    install(TARGETS atomls)
    install(DIRECTORY editors/vim editors/neovim DESTINATION "${CMAKE_INSTALL_DATADIR}/atom/editors")
    install(FILES docs/ATOM.md docs/editors.md DESTINATION "${CMAKE_INSTALL_DATADIR}/atom")
endif()

install(TARGETS atom_static EXPORT AtomTargets)
set(atom_private_archives gc atom_unicode atom_hash)
if(ATOM_WITH_JSON)
    list(APPEND atom_private_archives atom_json)
endif()
if(ATOM_WITH_REGEX)
    list(APPEND atom_private_archives pcre2-8-static)
endif()
if(ATOM_WITH_RANDOM)
    list(APPEND atom_private_archives atom_pcg)
endif()
if(ATOM_WITH_UV)
    list(APPEND atom_private_archives uv_a)
endif()
if(ATOM_WITH_JIT)
    list(APPEND atom_private_archives atom_mir)
endif()
if(ATOM_WITH_HTTP)
    list(APPEND atom_private_archives atom_llhttp)
endif()
if(ATOM_WITH_ARCHIVE)
    list(APPEND atom_private_archives atom_miniz)
endif()
if(ATOM_WITH_SQLITE)
    list(APPEND atom_private_archives atom_sqlite)
endif()
set(atom_private_libdir "${CMAKE_INSTALL_LIBDIR}/atom")
install(TARGETS ${atom_private_archives} EXPORT AtomTargets
    ARCHIVE DESTINATION "${atom_private_libdir}")
if(ATOM_WITH_FFI)
    install(FILES "${atom_ffi_archive}" DESTINATION "${atom_private_libdir}")
endif()
if(ATOM_WITH_TLS)
    install(FILES "${atom_tls_ssl}" "${atom_tls_crypto}" DESTINATION "${atom_private_libdir}")
endif()
if(ATOM_WITH_HTTP)
    install(FILES "${atom_curl_archive}" DESTINATION "${atom_private_libdir}")
endif()
install(FILES include/atom.h include/atom_native.h include/atom_native_collection.h include/atom_native_iter.h include/atom_extension.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/atom")
install(DIRECTORY licenses/ DESTINATION "${CMAKE_INSTALL_DATADIR}/atom/licenses")

set(atom_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/Atom")
configure_package_config_file(cmake/AtomConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/AtomConfig.cmake"
    INSTALL_DESTINATION "${atom_cmake_dir}"
    PATH_VARS atom_private_libdir)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/AtomConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion)
install(EXPORT AtomTargets NAMESPACE Atom:: DESTINATION "${atom_cmake_dir}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/AtomConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/AtomConfigVersion.cmake"
        DESTINATION "${atom_cmake_dir}")

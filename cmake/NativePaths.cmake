set(atom_targets atom_static gc atom_unicode atom_hash)
list(LENGTH atom_targets atom_required_archives)
foreach(module atom_json pcre2-8-static atom_pcg uv_a atom_ffi atom_mir atom_llhttp atom_curl atom_ssl atom_crypto atom_miniz atom_sqlite)
    if(TARGET ${module})
        list(APPEND atom_targets ${module})
    endif()
endforeach()
set(atom_build_paths "")
set(atom_install_paths "")
if(WIN32)
    set(atom_native_libs psapi user32 advapi32 iphlpapi userenv ws2_32 dbghelp ole32 shell32
        synchronization gdi32 crypt32 bcrypt normaliz)
elseif(APPLE)
    set(atom_native_libs "")
    set(atom_native_flags ${atom_curl_system})
else()
    set(atom_native_libs m dl pthread rt)
endif()
list(TRANSFORM atom_native_libs PREPEND "-l")
set(atom_system_paths "")
foreach(flag IN LISTS atom_native_libs atom_native_flags)
    string(APPEND atom_system_paths "    \"${flag}\",\n")
endforeach()
cmake_path(RELATIVE_PATH CMAKE_INSTALL_PREFIX BASE_DIRECTORY "${CMAKE_INSTALL_FULL_BINDIR}"
    OUTPUT_VARIABLE atom_install_root)
foreach(dependency IN LISTS atom_targets)
    string(APPEND atom_build_paths "    \"$<TARGET_FILE:${dependency}>\",\n")
    set(directory "${CMAKE_INSTALL_LIBDIR}")
    if(NOT dependency STREQUAL atom_static)
        string(APPEND directory "/atom")
    endif()
    string(APPEND atom_install_paths "    \"${directory}/$<TARGET_FILE_NAME:${dependency}>\",\n")
endforeach()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/native_paths.h" CONTENT
"static const char atom_build_include[] = \"${CMAKE_CURRENT_SOURCE_DIR}/include\";
static const char atom_install_include[] = \"${CMAKE_INSTALL_INCLUDEDIR}\";
static const char atom_install_root[] = \"${atom_install_root}\";
enum { atom_required_archives = ${atom_required_archives} };
static const char *const atom_build_archives[] = {
${atom_build_paths}};
static const char *const atom_install_archives[] = {
${atom_install_paths}};
static const char *const atom_native_system[] = {
${atom_system_paths}    NULL
};
")
target_include_directories(atom_cli PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>")

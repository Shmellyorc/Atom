include(ExternalProject)
if(NOT UNIX AND NOT MINGW)
    message(FATAL_ERROR "The bundled libffi build requires a Unix or MinGW toolchain with a POSIX shell and make.")
endif()
find_program(ATOM_MAKE NAMES gmake make REQUIRED)
find_program(ATOM_SH NAMES sh REQUIRED)
set(atom_ffi_host_arg "")
set(atom_ffi_flags "-O2")
if(MINGW)
    set(atom_ffi_host_arg "--host=${atom_mingw_host}")
else()
    string(APPEND atom_ffi_flags " -fPIC")
endif()
if(CMAKE_CROSSCOMPILING)
    if(CMAKE_C_COMPILER_TARGET)
        string(APPEND atom_ffi_flags " --target=${CMAKE_C_COMPILER_TARGET}")
    endif()
    if(NOT MINGW)
        if(CMAKE_C_COMPILER_TARGET)
            set(atom_ffi_host "${CMAKE_C_COMPILER_TARGET}")
        else()
            execute_process(COMMAND "${CMAKE_C_COMPILER}" -dumpmachine
                OUTPUT_VARIABLE atom_ffi_host OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        endif()
        set(atom_ffi_host_arg "--host=${atom_ffi_host}")
    endif()
    if(CMAKE_SYSROOT)
        string(APPEND atom_ffi_flags " --sysroot=${CMAKE_SYSROOT}")
    endif()
endif()
set(atom_ffi_prefix "${CMAKE_CURRENT_BINARY_DIR}/libffi")
set(atom_ffi_shell_prefix "${atom_external_root}/libffi")
set(atom_ffi_source_dir src/atom_libffi_build)
set(atom_ffi_archive "${atom_ffi_prefix}/lib/libffi.a")
file(MAKE_DIRECTORY "${atom_ffi_prefix}/include")
set(atom_ffi_url "https://github.com/libffi/libffi/releases/download/v3.8.2/libffi-3.8.2.tar.gz")
ExternalProject_Add(atom_libffi_build
    PREFIX "${atom_ffi_prefix}"
    SOURCE_DIR "${atom_ffi_prefix}/${atom_ffi_source_dir}"
    URL "${atom_ffi_url}"
    URL_HASH SHA256=a699fda2b090c4b46cb79cf60c4dacfce480eb05742c0de66acf3af174a47f92
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    CONFIGURE_COMMAND "${CMAKE_COMMAND}" -E env
                      "CC=${CMAKE_C_COMPILER}" "CFLAGS=${atom_ffi_flags}" "AR=${CMAKE_AR}" "RANLIB=${CMAKE_RANLIB}"
                      "${ATOM_SH}" "${atom_ffi_shell_prefix}/${atom_ffi_source_dir}/configure"
                      ${atom_ffi_host_arg} --disable-shared --enable-static --disable-docs
                      --prefix=${atom_ffi_shell_prefix} --libdir=${atom_ffi_shell_prefix}/lib
    BUILD_COMMAND "${ATOM_MAKE}"
    INSTALL_COMMAND "${ATOM_MAKE}" install
    INSTALL_BYPRODUCTS "${atom_ffi_archive}"
    LOG_CONFIGURE TRUE
    LOG_BUILD TRUE
    LOG_INSTALL TRUE
    LOG_OUTPUT_ON_FAILURE TRUE)
add_library(atom_ffi STATIC IMPORTED GLOBAL)
set_target_properties(atom_ffi PROPERTIES
    IMPORTED_LOCATION "${atom_ffi_archive}"
    INTERFACE_INCLUDE_DIRECTORIES "${atom_ffi_prefix}/include")
add_dependencies(atom_ffi atom_libffi_build)

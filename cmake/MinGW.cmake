if(CMAKE_C_COMPILER_TARGET)
    set(atom_mingw_target "${CMAKE_C_COMPILER_TARGET}")
else()
    execute_process(COMMAND "${CMAKE_C_COMPILER}" -dumpmachine
        OUTPUT_VARIABLE atom_mingw_target OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
endif()

if(atom_mingw_target MATCHES "^x86_64-")
    set(atom_mingw_host x86_64-w64-mingw32)
    set(atom_mingw_tls_target mingw64)
elseif(atom_mingw_target MATCHES "^(aarch64|arm64)-")
    set(atom_mingw_host aarch64-w64-mingw32)
    set(atom_mingw_tls_target mingwarm64)
else()
    message(FATAL_ERROR "Bundled Windows libraries require x86-64 or ARM64 MinGW (got ${atom_mingw_target}).")
endif()

if(CMAKE_HOST_WIN32)
    # Autoconf treats the colon in a drive letter as a POSIX path separator.
    find_program(ATOM_CYGPATH NAMES cygpath REQUIRED)
    execute_process(COMMAND "${ATOM_CYGPATH}" -u "${CMAKE_CURRENT_BINARY_DIR}"
        OUTPUT_VARIABLE atom_external_root OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
endif()

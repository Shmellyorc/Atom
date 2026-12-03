include(ExternalProject)
find_program(ATOM_BACKEND_MAKE NAMES gmake make REQUIRED)
find_program(ATOM_PERL NAMES perl REQUIRED)
find_program(ATOM_SH NAMES sh REQUIRED)
set(atom_tls_target "")
set(atom_tls_flags "-O2")
set(atom_curl_host "")
set(atom_crypto_system "")
set(atom_curl_system "")
set(atom_curl_env "")
if(WIN32)
    if(NOT MINGW)
        message(FATAL_ERROR "Bundled Windows TLS and HTTP require a MinGW toolchain.")
    endif()
    set(atom_tls_target "${atom_mingw_tls_target}")
    set(atom_curl_host "--host=${atom_mingw_host}")
    set(atom_crypto_system ws2_32 gdi32 advapi32 crypt32 user32 bcrypt)
    set(atom_curl_system ws2_32 crypt32 bcrypt iphlpapi advapi32 normaliz)
    set(atom_curl_env "LIBS=-lcrypt32 -lbcrypt")
elseif(UNIX)
    string(APPEND atom_tls_flags " -fPIC")
    if(APPLE AND ATOM_WITH_HTTP)
        # curl's Darwin resolver adds these frameworks to its static link flags.
        set(atom_curl_system -Wl,-framework,CoreFoundation -Wl,-framework,CoreServices
            -Wl,-framework,SystemConfiguration)
    endif()
    if(CMAKE_CROSSCOMPILING)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "aarch64")
            set(atom_tls_target linux-aarch64)
        elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
            set(atom_tls_target linux-x86_64)
        else()
            message(FATAL_ERROR "Bundled cross-Unix TLS supports Linux ARM64 and x86-64.")
        endif()
    endif()
else()
    message(FATAL_ERROR "Bundled TLS requires a Unix or x86-64 MinGW toolchain.")
endif()
if(CMAKE_CROSSCOMPILING)
    if(CMAKE_C_COMPILER_TARGET)
        string(APPEND atom_tls_flags " --target=${CMAKE_C_COMPILER_TARGET}")
    endif()
    if(NOT WIN32)
        if(CMAKE_C_COMPILER_TARGET)
            set(atom_transport_host "${CMAKE_C_COMPILER_TARGET}")
        else()
            execute_process(COMMAND "${CMAKE_C_COMPILER}" -dumpmachine
                OUTPUT_VARIABLE atom_transport_host OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        endif()
        set(atom_curl_host "--host=${atom_transport_host}")
    endif()
    if(CMAKE_SYSROOT)
        string(APPEND atom_tls_flags " --sysroot=${CMAKE_SYSROOT}")
    endif()
endif()
set(atom_transport_tools "CC=${CMAKE_C_COMPILER}" "AR=${CMAKE_AR}" "RANLIB=${CMAKE_RANLIB}")
if(WIN32 AND CMAKE_RC_COMPILER)
    list(APPEND atom_transport_tools "RC=${CMAKE_RC_COMPILER}")
endif()
set(atom_tls_prefix "${CMAKE_CURRENT_BINARY_DIR}/openssl")
set(atom_tls_shell_prefix "${atom_external_root}/openssl")
set(atom_tls_source_dir src/atom_openssl_build)
set(atom_tls_ssl "${atom_tls_prefix}/lib/libssl.a")
set(atom_tls_crypto "${atom_tls_prefix}/lib/libcrypto.a")
file(MAKE_DIRECTORY "${atom_tls_prefix}/include")
set(atom_openssl_url "https://github.com/openssl/openssl/releases/download/openssl-4.1.1/openssl-4.1.1.tar.gz")
ExternalProject_Add(atom_openssl_build
    EXCLUDE_FROM_ALL TRUE
    PREFIX "${atom_tls_prefix}"
    SOURCE_DIR "${atom_tls_prefix}/${atom_tls_source_dir}"
    URL "${atom_openssl_url}"
    URL_HASH SHA256=cb6a1080edd2f71fd0cf785d57df479fe67998aa166151f407cb50e50db8fc62
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    CONFIGURE_COMMAND "${CMAKE_COMMAND}" -E env ${atom_transport_tools} "CFLAGS=${atom_tls_flags}"
        "${ATOM_PERL}" "${atom_tls_shell_prefix}/${atom_tls_source_dir}/Configure"
        ${atom_tls_target} no-shared no-tests no-apps no-docs no-module
        --prefix=${atom_tls_shell_prefix} --libdir=lib --openssldir=${ATOM_OPENSSL_DIR}
    BUILD_COMMAND "${ATOM_BACKEND_MAKE}" -j4 build_libs
    INSTALL_COMMAND "${ATOM_BACKEND_MAKE}" install_dev
    INSTALL_BYPRODUCTS "${atom_tls_ssl}" "${atom_tls_crypto}"
    LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE LOG_OUTPUT_ON_FAILURE TRUE)
foreach(component ssl crypto)
    add_library(atom_${component} STATIC IMPORTED GLOBAL)
    set_target_properties(atom_${component} PROPERTIES
        IMPORTED_LOCATION "${atom_tls_${component}}"
        INTERFACE_INCLUDE_DIRECTORIES "${atom_tls_prefix}/include")
    add_dependencies(atom_${component} atom_openssl_build)
endforeach()
set_property(TARGET atom_crypto PROPERTY INTERFACE_LINK_LIBRARIES "${atom_crypto_system}")

if(ATOM_WITH_HTTP)
    set(atom_http_prefix "${CMAKE_CURRENT_BINARY_DIR}/curl")
    set(atom_http_shell_prefix "${atom_external_root}/curl")
    set(atom_http_source_dir src/atom_curl_build)
    set(atom_curl_archive "${atom_http_prefix}/lib/libcurl.a")
    # curl converts -I flags to -isystem. Use the compiler's user include search for OpenSSL.
    set(atom_curl_environment "${CMAKE_COMMAND}" -E env --unset=C_INCLUDE_PATH
        "CPATH=${atom_tls_prefix}/include")
    file(MAKE_DIRECTORY "${atom_http_prefix}/include")
    ExternalProject_Add(atom_curl_build
        EXCLUDE_FROM_ALL TRUE
        PREFIX "${atom_http_prefix}"
        SOURCE_DIR "${atom_http_prefix}/${atom_http_source_dir}"
        DEPENDS atom_openssl_build
        URL "https://curl.se/download/curl-8.23.0.tar.xz"
        URL_HASH SHA256=8dadd7d2536a314f982ad05a651b713f426bf7d02cc2c76cffb9796f2218e6c5
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        CONFIGURE_COMMAND ${atom_curl_environment}
            ${atom_transport_tools} ${atom_curl_env} "CFLAGS=${atom_tls_flags} -std=gnu17"
            "CPPFLAGS=" "LDFLAGS=-L${atom_tls_shell_prefix}/lib" "PKG_CONFIG=no"
            "${ATOM_SH}" "${atom_http_shell_prefix}/${atom_http_source_dir}/configure" ${atom_curl_host}
            --prefix=${atom_http_shell_prefix} --libdir=${atom_http_shell_prefix}/lib
            --disable-shared --enable-static --with-openssl
            --without-zlib --without-brotli --without-zstd --without-libpsl --without-libidn2
            --without-nghttp2 --without-nghttp3 --without-ngtcp2 --without-quiche
            --without-libssh2 --without-libssh --without-libgsasl --without-libuv
            --disable-ldap --disable-ldaps --disable-ftp --disable-file --disable-dict
            --disable-telnet --disable-tftp --disable-pop3 --disable-imap
            --disable-smtp --disable-gopher --disable-rtsp --disable-mqtt --disable-ipfs
            --disable-manual --disable-docs
        BUILD_COMMAND ${atom_curl_environment} "${ATOM_BACKEND_MAKE}" -j4 -C lib
        INSTALL_COMMAND ${atom_curl_environment} "${ATOM_BACKEND_MAKE}" -C include install
            COMMAND ${atom_curl_environment} "${ATOM_BACKEND_MAKE}" -C lib install
        INSTALL_BYPRODUCTS "${atom_curl_archive}"
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE LOG_OUTPUT_ON_FAILURE TRUE)
    add_library(atom_curl STATIC IMPORTED GLOBAL)
    set_target_properties(atom_curl PROPERTIES IMPORTED_LOCATION "${atom_curl_archive}"
        INTERFACE_INCLUDE_DIRECTORIES "${atom_http_prefix}/include"
        INTERFACE_COMPILE_DEFINITIONS CURL_STATICLIB
        INTERFACE_LINK_LIBRARIES "${atom_curl_system}")
    add_dependencies(atom_curl atom_curl_build)
endif()

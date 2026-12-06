# Keep this target an interpreter embedded by a single host worker.
foreach(feature ATOM_BUILD_SHARED ATOM_BUILD_CLI ATOM_BUILD_LSP ATOM_WITH_JIT
        ATOM_WITH_UV ATOM_WITH_FFI ATOM_WITH_TLS ATOM_WITH_HTTP ATOM_WITH_ARCHIVE ATOM_WITH_SQLITE)
    if(${feature})
        message(FATAL_ERROR "The browser build requires ${feature}=OFF. Use scripts/build-wasm.sh.")
    endif()
endforeach()

function(atom_wasm_link target)
    target_link_options(${target} PRIVATE
        -sASYNCIFY -sASYNCIFY_STACK_SIZE=1048576 -sSTACK_SIZE=1048576 -sSTACK_OVERFLOW_CHECK=2
        -sALLOW_MEMORY_GROWTH=1 -sINITIAL_HEAP=16777216 -sMAXIMUM_MEMORY=134217728
        -sABORTING_MALLOC=0 -sFILESYSTEM=0 -sDYNAMIC_EXECUTION=0 -sINVOKE_RUN=0
        -sMODULARIZE -sEXPORT_ES6 "-sENVIRONMENT=worker,node")
endfunction()

function(atom_add_web_runtime)
    add_executable(atom_web src/web/playground.c)
    target_link_libraries(atom_web PRIVATE Atom::Static)
    target_compile_options(atom_web PRIVATE -Wall -Wextra -Wpedantic)
    atom_wasm_link(atom_web)
    target_link_options(atom_web PRIVATE --no-entry "-sEXPORTED_FUNCTIONS=['_malloc','_free']"
        "-sEXPORTED_RUNTIME_METHODS=['ccall','HEAPU8','UTF8ToString']")
    set_target_properties(atom_web PROPERTIES OUTPUT_NAME atom SUFFIX ".mjs")

    add_executable(atom_wasm_probe EXCLUDE_FROM_ALL tests/wasm/probe.c)
    target_link_libraries(atom_wasm_probe PRIVATE Atom::Static gc)
    atom_wasm_link(atom_wasm_probe)
    target_link_options(atom_wasm_probe PRIVATE --no-entry "-sEXPORTED_FUNCTIONS=['_malloc','_free']"
        "-sEXPORTED_RUNTIME_METHODS=['ccall','HEAPU8']")
    set_target_properties(atom_wasm_probe PROPERTIES SUFFIX ".mjs")
endfunction()

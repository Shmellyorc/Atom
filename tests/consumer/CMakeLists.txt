cmake_minimum_required(VERSION 3.25)
project(AtomConsumer LANGUAGES C)

find_package(Atom ${ATOM_TEST_PACKAGE_VERSION} EXACT CONFIG REQUIRED)
find_package(Threads REQUIRED)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin/$<CONFIG>")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin/$<CONFIG>")

add_executable(embed-static ../embed.c)
target_link_libraries(embed-static PRIVATE Atom::Static Threads::Threads)
target_compile_options(embed-static PRIVATE -UNDEBUG)

add_executable(embed-shared ../../examples/embed.c)
target_link_libraries(embed-shared PRIVATE Atom::Shared)

add_library(ffi-fixture SHARED ../fixture.c)
target_link_libraries(ffi-fixture PRIVATE Threads::Threads)
add_library(native-extension SHARED ../../examples/extension.c)
get_target_property(atom_includes Atom::Static INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(native-extension PRIVATE ${atom_includes})
set_target_properties(ffi-fixture native-extension PROPERTIES PREFIX "")

add_executable(generated-app "${ATOM_GENERATED_APP}")
target_link_libraries(generated-app PRIVATE Atom::Static)

add_executable(dispatch-vm ../dispatch-guarantees.c)
target_compile_options(dispatch-vm PRIVATE -UNDEBUG)
target_link_libraries(dispatch-vm PRIVATE Atom::Static Threads::Threads)

get_filename_component(atom_dispatch_directory "${ATOM_GENERATED_DISPATCH}" DIRECTORY)
add_executable(dispatch-aot ../dispatch-guarantees.c)
target_compile_definitions(dispatch-aot PRIVATE DISPATCH_AOT)
target_compile_options(dispatch-aot PRIVATE -UNDEBUG)
target_include_directories(dispatch-aot PRIVATE "${atom_dispatch_directory}")
target_link_libraries(dispatch-aot PRIVATE Atom::Static Threads::Threads)

add_executable(fusion-vm ../fusion-vm.c ../../src/vm/execute.c)
target_include_directories(fusion-vm PRIVATE ../../src)
target_compile_definitions(fusion-vm PRIVATE ATOM_TEST_FUSION
    $<$<BOOL:${ATOM_TEST_THREADED}>:ATOM_COMPUTED_GOTO>)
target_compile_options(fusion-vm PRIVATE -UNDEBUG)
target_link_libraries(fusion-vm PRIVATE Atom::Static Threads::Threads)

if(MINGW)
    foreach(target embed-static embed-shared ffi-fixture native-extension generated-app dispatch-vm dispatch-aot fusion-vm)
        target_link_options(${target} PRIVATE -static)
    endforeach()
endif()

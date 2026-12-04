cmake_minimum_required(VERSION 3.25)
project(AtomCollectorBenchmark LANGUAGES C)

find_package(Atom CONFIG REQUIRED)
find_path(BDWGC_HEADERS gc.h REQUIRED)

add_executable(atom-collector probe.c)
set_target_properties(atom-collector PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON)
target_include_directories(atom-collector PRIVATE ../../src "${BDWGC_HEADERS}")
target_link_libraries(atom-collector PRIVATE Atom::Static)

# =============================================================================
# kdb - a self-contained, TLS-secured, primary/standby replicated key-value store.
#
# This is a standalone CMake project (no external in-house build system). It
# builds a static library `kdbcluster` from the sources under src/, and a
# stress-test / demo executable `testcluster` from tests/.
#
# Build:
#   see scripts/build.sh (one-click), or:
#     cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#     cmake --build build -j
#
# Note: depends on Linux-only interfaces (epoll, etc.); build/run on Linux.
# =============================================================================
cmake_minimum_required(VERSION 3.5)
project(kdb CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Release: explicit -O3 (GCC/Clang). MSVC Release uses /O2 by default.
if(NOT MSVC)
    set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")
endif()

# Single self-contained build: disable the DLL export/import decorations.
add_definitions(-D__DISABLE_KDB_DLL__)

set(KDB_ROOT "${CMAKE_CURRENT_LIST_DIR}")

# Public headers + internal module headers (flat include strategy).
include_directories(
    ${KDB_ROOT}/include/kdb
    ${KDB_ROOT}/src/base
    ${KDB_ROOT}/src/util
    ${KDB_ROOT}/src/db
    ${KDB_ROOT}/src/rpc
    ${KDB_ROOT}/src/network
    ${KDB_ROOT}/src/cluster)

# Collect library sources from every internal module.
set(KDB_SRC_DIRS base util db rpc network cluster)
set(KDB_SOURCES "")
foreach(_m ${KDB_SRC_DIRS})
    file(GLOB _srcs "${KDB_ROOT}/src/${_m}/*.cpp")
    list(APPEND KDB_SOURCES ${_srcs})
endforeach()

# Static-link Boost and OpenSSL so the binary does not depend on runtime .so packages.
set(Boost_USE_STATIC_LIBS ON)
set(Boost_USE_MULTITHREADED ON)
set(OPENSSL_USE_STATIC_LIBS TRUE)

find_package(OpenSSL REQUIRED)
find_package(Boost REQUIRED COMPONENTS filesystem system date_time)

add_library(kdbcluster STATIC ${KDB_SOURCES})
target_include_directories(kdbcluster PUBLIC ${KDB_ROOT}/include/kdb)
target_link_libraries(kdbcluster PUBLIC
    OpenSSL::SSL
    OpenSSL::Crypto
    Boost::filesystem
    Boost::system
    Boost::date_time
    pthread
    dl)

# Stress-test / demo executable.
option(KDB_BUILD_TESTS "Build the cluster stress-test executable" ON)
if(KDB_BUILD_TESTS)
    file(GLOB KDB_TEST_SOURCES "${KDB_ROOT}/tests/cluster/*.cpp")
    add_executable(testcluster ${KDB_TEST_SOURCES})
    target_include_directories(testcluster PRIVATE ${KDB_ROOT}/tests/cluster)
    target_link_libraries(testcluster PRIVATE kdbcluster)
endif()

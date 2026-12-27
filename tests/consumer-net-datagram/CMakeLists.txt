# SPDX-License-Identifier: Apache-2.0
#
# A consumer that sends and receives datagrams with a loop of its own and is built without exceptions
# and RTTI, core-cpp included, as the modules of some engines are.
#
#   cmake -S tests/consumer-net-datagram -B out/consumer-net-datagram -DCORE_CPP_SOURCE_DIR=<core-cpp>
#   cmake --build out/consumer-net-datagram
#   ctest --test-dir out/consumer-net-datagram --output-on-failure
#
# What it asserts is the promise docs/modules/net.md makes for core::net_datagram: that its link closure
# holds no event loop, no coroutine and nothing of the platform layer but Winsock's start-up, and that
# a throw, a `try`, a dynamic_cast or a typeid anywhere in that closure fails the build. The flags are set
# here rather than by the caller, so no build of this project can pass without them; the closure alone
# is built (EXCLUDE_FROM_ALL), and the rest of core-cpp keeps its exceptions.
#
# CORE_CPP_CONSUMER_WITH_EXCEPTIONS=ON builds the same program as an ordinary one.
cmake_minimum_required(VERSION 3.25...3.31)
project(core-cpp-consumer-net-datagram VERSION 1.0.0 LANGUAGES CXX)

if(NOT DEFINED CORE_CPP_SOURCE_DIR)
    get_filename_component(CORE_CPP_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
endif()
if(NOT EXISTS "${CORE_CPP_SOURCE_DIR}/cmake/CoreCppModules.cmake")
    message(FATAL_ERROR
        "consumer-net-datagram: CORE_CPP_SOURCE_DIR ('${CORE_CPP_SOURCE_DIR}') is not a core-cpp source tree.")
endif()
# With forward slashes: CPM writes the path into a CMake file, where a backslash is an escape.
file(TO_CMAKE_PATH "${CORE_CPP_SOURCE_DIR}" CORE_CPP_SOURCE_DIR)
option(CORE_CPP_CONSUMER_WITH_EXCEPTIONS "Build with exceptions and RTTI" OFF)

enable_testing()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/W4 /WX /utf-8)
else()
    add_compile_options(-Wall -Wextra -Werror)
endif()
if(NOT CORE_CPP_CONSUMER_WITH_EXCEPTIONS)
    if(MSVC)
        # MSVC has no switch that refuses a `throw`: /EHs-c- compiles one, with a warning /WX makes an
        # error (C4530), and _HAS_EXCEPTIONS=0 is what the standard library asks. C4577 says that a
        # `noexcept` cannot be enforced without exceptions, which is what such a consumer chose.
        string(REGEX REPLACE "/EH[a-z-]+" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
        string(REGEX REPLACE "/GR-?" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
        add_compile_options(/EHs-c- /GR- /wd4577)
        add_compile_definitions(_HAS_EXCEPTIONS=0)
    else()
        add_compile_options(-fno-exceptions -fno-rtti)
    endif()
endif()

include("${CORE_CPP_SOURCE_DIR}/cmake/CPM.cmake")
CPMAddPackage(
    NAME core-cpp
    SOURCE_DIR "${CORE_CPP_SOURCE_DIR}"
    SYSTEM YES
    EXCLUDE_FROM_ALL YES
    OPTIONS "CORE_CPP_WERROR ON" "CORE_CPP_WITH_TUI OFF" "CORE_CPP_WITH_TLS OFF" "CORE_CPP_WITH_FS OFF"
            "CORE_CPP_WITH_HTTP OFF")

if(NOT TARGET core::net_datagram)
    message(FATAL_ERROR "consumer-net-datagram: core::net_datagram is not a target")
endif()

# The link closure of core::net_datagram, walked as tests/consumer-tui-core walks core::tui_core's. Here
# the walk collects core-cpp's real targets and holds them to a list, so that a dependency nobody
# thought of is refused, not only the ones somebody named.
set(pending core::net_datagram)
set(seen "")
set(closure "")
while(pending)
    list(POP_FRONT pending current)
    while(current MATCHES "^\\$<LINK_ONLY:(.+)>$")
        set(current "${CMAKE_MATCH_1}")
    endwhile()
    if(current IN_LIST seen OR NOT TARGET "${current}")
        continue()
    endif()
    list(APPEND seen "${current}")
    get_target_property(aliased "${current}" ALIASED_TARGET)
    if(aliased)
        list(APPEND pending "${aliased}")
        continue()
    endif()
    if(current MATCHES "^core-cpp-")
        list(APPEND closure "${current}")
    endif()
    get_target_property(links "${current}" INTERFACE_LINK_LIBRARIES)
    if(links)
        list(APPEND pending ${links})
    endif()
endwhile()
list(SORT closure)
set(allowed core-cpp-base core-cpp-net_datagram core-cpp-net_types core-cpp-platform_winsock)
if(NOT closure STREQUAL allowed)
    message(FATAL_ERROR
        "consumer-net-datagram: core::net_datagram links '${closure}', and may link '${allowed}' "
        "(cmake/CoreCppModules.cmake): a program without exceptions links it.")
endif()
message(STATUS "consumer-net-datagram: core::net_datagram links ${closure} and nothing else of core-cpp")

add_executable(consumer-net-datagram main.cpp)
target_link_libraries(consumer-net-datagram PRIVATE core::net_datagram)
add_test(NAME consumer-net-datagram COMMAND consumer-net-datagram)
set_tests_properties(consumer-net-datagram PROPERTIES TIMEOUT 60)

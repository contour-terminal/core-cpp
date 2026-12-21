# SPDX-License-Identifier: Apache-2.0

# core::text: IDNA domain names to ASCII under named profiles, on libunicode's UTS #46 (its mapping
# table, NFC, Punycode and validity criteria). What core-cpp adds is the profiles and the rules beside
# UTS #46 they carry: the URL Standard's forbidden domain code points and the DNS length with a trailing
# dot. libunicode's own suite runs IdnaTestV2.txt; this one tests the profiles.
core_cpp_add_module(text KIND STATIC
    HEADERS
        DomainName.hpp
    SOURCES
        DomainName.cpp
    PUBLIC_LIBS core::base
    PRIVATE_LIBS unicode::unicode)

core_cpp_add_test(text
    SOURCES
        DomainName_test.cpp)

# What a refusal allocates: a binary of its own because it replaces the global allocation functions.
# Not under a sanitizer, whose runtime defines those functions itself, and not against a Windows DLL,
# whose allocations a program's replacement never sees (src/core/net/CMakeLists.txt, net_alloc).
if(NOT CORE_CPP_SANITIZERS AND NOT (WIN32 AND CORE_CPP_BUILD_SHARED))
    core_cpp_add_test(text NAME text_alloc
        SOURCES TextAllocation_test.cpp ../testing/ReplacedGlobalAllocation.cpp)
endif()

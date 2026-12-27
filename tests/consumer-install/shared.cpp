// SPDX-License-Identifier: Apache-2.0
//
// A shared library with every object of the installed core::net inside it, which on ELF links only if
// they are position-independent: what core-cpp_POSITION_INDEPENDENT_CODE promises.

#include <core/net/IoBackend.hpp>

bool makesDefaultBackend();

bool makesDefaultBackend()
{
    return core::net::makeDefaultBackend().value() != nullptr;
}

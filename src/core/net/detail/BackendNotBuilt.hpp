// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// What every platform's `DefaultBackend.cpp` answers for a backend it does not build. Private to
/// `core::net`.

#include <core/net/NetError.hpp>

namespace core::net::detail
{

/// @return @c NetErrorCode::Unsupported, systemCode 0.
[[nodiscard]] inline NetError backendNotBuilt()
{
    return makeNetError(NetErrorCode::Unsupported, 0, "this platform does not build that backend");
}

} // namespace core::net::detail

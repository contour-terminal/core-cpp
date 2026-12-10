// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatureReport.hpp>

namespace core::detail
{

CpuFeatures armCpuFeaturesTheSystemReports() noexcept
{
    // A system core-cpp has no reader for (Emscripten, WASI, the BSDs but FreeBSD, illumos): nothing
    // is reported, so the portable engines run. A reader no build compiles would rot unnoticed.
    return {};
}

} // namespace core::detail

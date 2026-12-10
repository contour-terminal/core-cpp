// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatureReport.hpp>

#ifdef __aarch64__
    #include <sys/auxv.h>

    #include <asm/hwcap.h>
#endif

namespace core::detail
{

CpuFeatures armCpuFeaturesTheSystemReports() noexcept
{
    auto features = CpuFeatures {};
#ifdef __aarch64__
    // The kernel's statement of what user space may execute: the same bits /proc/cpuinfo renders as
    // its Features line, which LinuxCpuFeatures_test.cpp compares this with.
    if ((::getauxval(AT_HWCAP) & HWCAP_SHA2) != 0)
        features.enable(CpuFeature::ArmSha2);
#endif
    return features;
}

} // namespace core::detail

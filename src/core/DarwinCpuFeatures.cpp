// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatureReport.hpp>

#ifdef __aarch64__
    #include <sys/sysctl.h>
#endif

namespace core::detail
{

CpuFeatures armCpuFeaturesTheSystemReports() noexcept
{
    auto features = CpuFeatures {};
#ifdef __aarch64__
    // macOS names each Armv8 feature under hw.optional.arm; a key this release does not know is an
    // error, which reads as absent.
    auto present = 0;
    auto size = sizeof(present);
    if (::sysctlbyname("hw.optional.arm.FEAT_SHA256", &present, &size, nullptr, 0) == 0 && present != 0)
        features.enable(CpuFeature::ArmSha2);
#endif
    return features;
}

} // namespace core::detail

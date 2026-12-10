// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatureReport.hpp>

#ifdef _M_ARM64
    #include <Windows.h>
#endif

namespace core::detail
{

CpuFeatures armCpuFeaturesTheSystemReports() noexcept
{
    auto features = CpuFeatures {};
#ifdef _M_ARM64
    // Windows states the ARMv8 cryptographic extension (AES, SHA-1 and SHA-256) as one feature, so a
    // CPU with SHA-256 and without AES reads as having neither. That errs toward the portable engine,
    // which is correct, only slower.
    if (::IsProcessorFeaturePresent(PF_ARM_V8_CRYPTO_INSTRUCTIONS_AVAILABLE) != 0)
        features.enable(CpuFeature::ArmSha2);
#endif
    return features;
}

} // namespace core::detail

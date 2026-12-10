// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatureReport.hpp>

#ifdef __aarch64__
    #include <sys/auxv.h>
#endif

namespace core::detail
{

CpuFeatures armCpuFeaturesTheSystemReports() noexcept
{
    auto features = CpuFeatures {};
#ifdef __aarch64__
    // FreeBSD's spelling of Linux's getauxval(), with the same HWCAP bits (<machine/elf.h>, which
    // <sys/auxv.h> includes). A failure leaves the value zero, which reads as absent.
    auto hwcap = 0UL;
    if (::elf_aux_info(AT_HWCAP, &hwcap, static_cast<int>(sizeof(hwcap))) == 0 && (hwcap & HWCAP_SHA2) != 0)
        features.enable(CpuFeature::ArmSha2);
#endif
    return features;
}

} // namespace core::detail

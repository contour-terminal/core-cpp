// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// Domain names to ASCII by UTS #46 (Unicode IDNA Compatibility Processing), under a row of named
/// options rather than hard-wired flags. The Unicode algorithms and data are libunicode's
/// (`libunicode/idna.h`, Nontransitional Processing); this adds the named profiles and the rules
/// beside UTS #46 that they carry: the URL Standard's forbidden domain code points, and a DNS length
/// check that may accept the root label of a trailing dot.

#include <core/text/TextExport.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace core::text
{

/// Why a domain name was refused. The first failure found is reported.
enum class DomainNameError : std::uint8_t
{
    Empty = 0,           ///< The name is empty, or nothing is left of it after mapping (U+00AD alone).
    TooLong,             ///< The input is longer than `maxInputBytes`, or the result longer than 253 bytes.
    LabelTooLong,        ///< A label of the result is longer than 63 bytes.
    EmptyLabel,          ///< A label is empty, where the DNS length is checked.
    DisallowedCodePoint, ///< A code point is disallowed (UTS #46, V7), or not STD3 ASCII (U1).
    InvalidPunycode,     ///< An `xn--` label is not Punycode of a valid, NFC, non-ASCII label (P4, A3, V1).
    BidiRule,            ///< A label of a bidi domain name breaks RFC 5893, section 2 (B1 to B6).
    ContextJ,            ///< A ZERO WIDTH (NON-)JOINER is not where RFC 5892, appendix A, allows it.
    HyphenRule,          ///< A hyphen where CheckHyphens refuses it, or an `xn--` prefix it would allow.
    LeadingMark,         ///< A label begins with a combining mark (V6).
    InvalidUtf8,         ///< The input is not UTF-8.
    ForbiddenCodePoint,  ///< The result holds a forbidden domain code point of the URL Standard.
};

/// Whether one of the checks runs.
enum class Check : std::uint8_t
{
    Off = 0,
    On,
};

/// What the DNS length check makes of the empty root label a trailing dot leaves.
enum class RootLabel : std::uint8_t
{
    Accepted = 0, ///< `example.com.` is a fully qualified name; the dot counts toward no length.
    Refused,      ///< The empty root label is an empty label, as UTS #46's VerifyDnsLength has it.
};

/// The flags of UTS #46's ToASCII (Nontransitional; Transitional Processing is deprecated), the
/// checks beside it, and the input bound. A profile of DomainNameProfiles names a row.
struct DomainNameOptions
{
    Check hyphens = Check::Off;                ///< CheckHyphens.
    Check bidi = Check::On;                    ///< CheckBidi.
    Check joiners = Check::On;                 ///< CheckJoiners.
    Check std3Rules = Check::Off;              ///< UseSTD3ASCIIRules.
    Check dnsLength = Check::Off;              ///< The result at most 253 bytes, every label 1 to 63.
    RootLabel rootLabel = RootLabel::Accepted; ///< The trailing dot, where `dnsLength` is on.
    /// The URL Standard's forbidden domain code points (C0 controls, space, `#`, `%`, `/`, `:`,
    /// `<`, `>`, `?`, `@`, `[`, `\`, `]`, `^`, `|` and DEL) refused in the result.
    Check forbiddenCodePoints = Check::Off;
    std::size_t maxInputBytes = 4'096; ///< A longer input is refused before anything is allocated.

    /// Member-wise equality.
    [[nodiscard]] constexpr bool operator==(DomainNameOptions const&) const noexcept = default;
};

/// A named DomainNameOptions.
struct DomainNameProfileRow
{
    std::string_view name;     ///< What domainNameProfile() looks the row up by.
    DomainNameOptions options; ///< The flags the name stands for.
};

/// The named profiles.
///
/// - `whatwg`: the URL Standard's domain to ASCII with beStrict false: CheckBidi and CheckJoiners,
///   and the forbidden domain code points refused. `_dmarc.x` and `r3---sn-abc.googlevideo.com` pass.
/// - `wasi`: `whatwg` plus the DNS length check: at most 253 bytes without a trailing dot, every label
///   1 to 63 bytes, the root label of a trailing dot accepted. What WASI's name lookup uses.
/// - `conformance`: the flags IdnaTestV2.txt is written for, every UTS #46 check on and the root
///   label an empty label. For tests, not for names a program resolves.
inline constexpr auto DomainNameProfiles = std::to_array<DomainNameProfileRow>({
    { .name = "whatwg", .options = { .forbiddenCodePoints = Check::On } },
    { .name = "wasi", .options = { .dnsLength = Check::On, .forbiddenCodePoints = Check::On } },
    { .name = "conformance",
      .options = { .hyphens = Check::On,
                   .std3Rules = Check::On,
                   .dnsLength = Check::On,
                   .rootLabel = RootLabel::Refused } },
});

/// The options of a named profile of DomainNameProfiles.
/// @param name The profile's name. An unknown name is a precondition violation (Require).
/// @return Its options.
[[nodiscard]] CORE_TEXT_API DomainNameOptions const& domainNameProfile(std::string_view name);

/// UTS #46 ToASCII of a domain name (libunicode's `idna_to_ascii`, Nontransitional), then the
/// forbidden code points and the DNS length, each only as @p options asks. Bounded: an input longer
/// than `maxInputBytes` is refused before anything is allocated.
/// @param utf8Name The name, in UTF-8.
/// @param options The flags, usually a row of DomainNameProfiles.
/// @return The ASCII name, lower case, or the first reason it was refused.
[[nodiscard]] CORE_TEXT_API std::expected<std::string, DomainNameError> toAsciiDomainName(
    std::string_view utf8Name, DomainNameOptions const& options);

} // namespace core::text

// SPDX-License-Identifier: Apache-2.0
#include <core/text/DomainName.hpp>

#include <core/Assert.hpp>

#include <libunicode/idna.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

namespace core::text
{

namespace
{

    /// The longest name and label the DNS carries (RFC 1035, section 2.3.4), in bytes.
    constexpr std::size_t MaxNameBytes = 253;
    constexpr std::size_t MaxLabelBytes = 63;

    /// The URL Standard's forbidden domain code points beside the C0 controls and DEL.
    constexpr std::string_view ForbiddenDomainPunctuation = " #%/:<>?@[\\]^|";
    constexpr unsigned char LastC0Control = 0x1F;
    constexpr unsigned char Delete = 0x7F;

    [[nodiscard]] constexpr unicode::Idna_Flag flagOf(Check check) noexcept
    {
        return check == Check::On ? unicode::Idna_Flag::On : unicode::Idna_Flag::Off;
    }

    /// What each of libunicode's reasons is reported as.
    struct ErrorRow
    {
        unicode::Idna_Error idna;
        DomainNameError domainName;
    };

    constexpr auto ErrorRows = std::to_array<ErrorRow>({
        { .idna = unicode::Idna_Error::Invalid_Utf8, .domainName = DomainNameError::InvalidUtf8 },
        { .idna = unicode::Idna_Error::Input_Too_Long, .domainName = DomainNameError::TooLong },
        { .idna = unicode::Idna_Error::Empty_Domain_Name, .domainName = DomainNameError::Empty },
        { .idna = unicode::Idna_Error::Disallowed_Code_Point,
          .domainName = DomainNameError::DisallowedCodePoint },
        { .idna = unicode::Idna_Error::Not_Std3_Ascii, .domainName = DomainNameError::DisallowedCodePoint },
        { .idna = unicode::Idna_Error::Invalid_Punycode, .domainName = DomainNameError::InvalidPunycode },
        { .idna = unicode::Idna_Error::Not_Nfc, .domainName = DomainNameError::InvalidPunycode },
        { .idna = unicode::Idna_Error::Hyphen_At_Third_And_Fourth,
          .domainName = DomainNameError::HyphenRule },
        { .idna = unicode::Idna_Error::Hyphen_At_Start_Or_End, .domainName = DomainNameError::HyphenRule },
        { .idna = unicode::Idna_Error::Ace_Prefix, .domainName = DomainNameError::HyphenRule },
        { .idna = unicode::Idna_Error::Label_Separator, .domainName = DomainNameError::InvalidPunycode },
        { .idna = unicode::Idna_Error::Leading_Combining_Mark, .domainName = DomainNameError::LeadingMark },
        { .idna = unicode::Idna_Error::Context_J, .domainName = DomainNameError::ContextJ },
        { .idna = unicode::Idna_Error::Bidi_Rule, .domainName = DomainNameError::BidiRule },
        { .idna = unicode::Idna_Error::Empty_Label, .domainName = DomainNameError::EmptyLabel },
        { .idna = unicode::Idna_Error::Label_Too_Long, .domainName = DomainNameError::LabelTooLong },
        { .idna = unicode::Idna_Error::Domain_Name_Too_Long, .domainName = DomainNameError::TooLong },
    });

    [[nodiscard]] DomainNameError domainNameErrorOf(unicode::Idna_Error error)
    {
        auto const* const found = std::ranges::find(ErrorRows, error, &ErrorRow::idna);
        Require(found != ErrorRows.end());
        return found->domainName;
    }

    /// Compares the byte, not the char: char is unsigned on aarch64, where a `c >= 0` test is always
    /// true and GCC's -Wtype-limits says so.
    [[nodiscard]] constexpr bool isForbiddenDomainCodePoint(char c) noexcept
    {
        auto const byte = static_cast<unsigned char>(c);
        return byte <= LastC0Control || byte == Delete || ForbiddenDomainPunctuation.contains(c);
    }

    /// The DNS length (UTS #46, section 4.2, step 4), over the ASCII result, with the root label of a
    /// trailing dot as @p rootLabel says.
    std::expected<void, DomainNameError> verifyDnsLength(std::string_view name, RootLabel rootLabel)
    {
        auto checked = name;
        if (rootLabel == RootLabel::Accepted && checked.size() > 1 && checked.ends_with('.'))
            checked.remove_suffix(1);
        for (auto const label: checked | std::views::split('.'))
        {
            if (std::ranges::empty(label))
                return std::unexpected { DomainNameError::EmptyLabel };
            if (std::ranges::size(label) > MaxLabelBytes)
                return std::unexpected { DomainNameError::LabelTooLong };
        }
        if (checked.size() > MaxNameBytes)
            return std::unexpected { DomainNameError::TooLong };
        return {};
    }

} // namespace

DomainNameOptions const& domainNameProfile(std::string_view name)
{
    auto const* const found = std::ranges::find(DomainNameProfiles, name, &DomainNameProfileRow::name);
    Require(found != DomainNameProfiles.end());
    return found->options;
}

std::expected<std::string, DomainNameError> toAsciiDomainName(std::string_view utf8Name,
                                                              DomainNameOptions const& options)
{
    if (utf8Name.size() > options.maxInputBytes)
        return std::unexpected { DomainNameError::TooLong };
    if (utf8Name.empty())
        return std::unexpected { DomainNameError::Empty };

    // VerifyDnsLength is core-cpp's own, below: UTS #46's refuses the root label of a trailing dot,
    // which the `wasi` profile accepts.
    auto const idnaOptions = unicode::idna_options {
        .check_hyphens = flagOf(options.hyphens),
        .check_bidi = flagOf(options.bidi),
        .check_joiners = flagOf(options.joiners),
        .use_std3_ascii_rules = flagOf(options.std3Rules),
        .verify_dns_length = unicode::Idna_Flag::Off,
        .ignore_invalid_punycode = unicode::Idna_Flag::Off,
        .max_input_length = options.maxInputBytes,
    };
    auto ascii = unicode::idna_to_ascii(utf8Name, idnaOptions);
    if (!ascii)
        return std::unexpected { domainNameErrorOf(ascii.error()) };

    if (options.forbiddenCodePoints == Check::On && std::ranges::any_of(*ascii, isForbiddenDomainCodePoint))
        return std::unexpected { DomainNameError::ForbiddenCodePoint };

    if (options.dnsLength == Check::On)
    {
        if (auto const length = verifyDnsLength(*ascii, options.rootLabel); !length)
            return std::unexpected { length.error() };
    }
    return std::move(ascii).value();
}

} // namespace core::text

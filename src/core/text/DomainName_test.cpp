// SPDX-License-Identifier: Apache-2.0
#include <core/text/DomainName.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <ranges>
#include <string>
#include <string_view>

using core::text::Check;
using core::text::DomainNameError;
using core::text::domainNameProfile;
using core::text::DomainNameProfiles;
using core::text::toAsciiDomainName;

namespace
{

/// The options of a named profile, found at compile time.
constexpr core::text::DomainNameOptions profileOf(std::string_view name)
{
    return std::ranges::find(DomainNameProfiles, name, &core::text::DomainNameProfileRow::name)->options;
}

constexpr auto Whatwg = profileOf("whatwg");
constexpr auto Wasi = profileOf("wasi");
constexpr auto Conformance = profileOf("conformance");

/// @p count labels of 63 `a`s, then one of @p lastLength, joined by dots.
std::string nameOf(std::size_t count, std::size_t lastLength)
{
    auto name = std::string {};
    for ([[maybe_unused]] auto const index: std::views::iota(std::size_t { 0 }, count))
        name += std::string(63, 'a') + '.';
    return name + std::string(lastLength, 'b');
}

} // namespace

TEST_CASE("The profiles are rows, each with its own flags", "[text][DomainName]")
{
    // By value: DomainNameProfiles is an inline variable, of which a shared core::text and the test
    // hold a copy each, so the row's address is not the library's.
    CHECK(domainNameProfile("wasi") == DomainNameProfiles[1].options);
    CHECK(domainNameProfile("wasi") != DomainNameProfiles[0].options);
    CHECK(DomainNameProfiles.size() == 3);
    CHECK(Whatwg.dnsLength == Check::Off);
    CHECK(Whatwg.std3Rules == Check::Off);
    CHECK(Whatwg.hyphens == Check::Off);
    CHECK(Whatwg.bidi == Check::On);
    CHECK(Whatwg.joiners == Check::On);
    CHECK(Wasi.dnsLength == Check::On);
    CHECK(Wasi.std3Rules == Check::Off);
    CHECK(Conformance.std3Rules == Check::On);
    CHECK(Conformance.hyphens == Check::On);
    CHECK(Whatwg.forbiddenCodePoints == Check::On);
    CHECK(Wasi.forbiddenCodePoints == Check::On);
    CHECK(Conformance.forbiddenCodePoints == Check::Off);
}

TEST_CASE("A Unicode label becomes Punycode", "[text][DomainName]")
{
    CHECK(toAsciiDomainName("b\xC3\xBC"
                            "cher.example",
                            Wasi)
          == std::string { "xn--bcher-kva.example" });
    CHECK(toAsciiDomainName("B\xC3\x9C"
                            "CHER.example",
                            Wasi)
          == std::string { "xn--bcher-kva.example" });
    CHECK(toAsciiDomainName("xn--bcher-kva.example", Wasi) == std::string { "xn--bcher-kva.example" });
}

TEST_CASE("An ASCII name passes through in lower case", "[text][DomainName]")
{
    CHECK(toAsciiDomainName("WWW.Example.COM", Wasi) == std::string { "www.example.com" });
    CHECK(toAsciiDomainName("localhost", Whatwg) == std::string { "localhost" });
}

TEST_CASE("Names real hosts use pass under wasi and whatwg, and fail the strict flags", "[text][DomainName]")
{
    for (auto const name:
         { std::string_view { "_dmarc.x" }, std::string_view { "r3---sn-abc.googlevideo.com" } })
    {
        INFO(name);
        CHECK(toAsciiDomainName(name, Wasi) == std::string { name });
        CHECK(toAsciiDomainName(name, Whatwg) == std::string { name });
        CHECK_FALSE(toAsciiDomainName(name, Conformance).has_value());
    }
    CHECK(toAsciiDomainName("_dmarc.x", Conformance)
          == std::unexpected { DomainNameError::DisallowedCodePoint });
    CHECK(toAsciiDomainName("r3---sn-abc.googlevideo.com", Conformance)
          == std::unexpected { DomainNameError::HyphenRule });
}

TEST_CASE("The DNS length is checked under wasi only", "[text][DomainName]")
{
    auto const longest = nameOf(3, 61); // 253 bytes
    REQUIRE(longest.size() == 253);
    CHECK(toAsciiDomainName(longest, Wasi) == longest);
    CHECK(toAsciiDomainName(longest + '.', Wasi) == longest + '.');

    auto const tooLong = nameOf(3, 62); // 254 bytes
    REQUIRE(tooLong.size() == 254);
    CHECK(toAsciiDomainName(tooLong, Wasi) == std::unexpected { DomainNameError::TooLong });
    CHECK(toAsciiDomainName(tooLong, Whatwg) == tooLong);

    auto const longLabel = std::string(64, 'a') + ".example";
    CHECK(toAsciiDomainName(longLabel, Wasi) == std::unexpected { DomainNameError::LabelTooLong });
    CHECK(toAsciiDomainName(longLabel, Whatwg) == longLabel);

    CHECK(toAsciiDomainName("a..b", Wasi) == std::unexpected { DomainNameError::EmptyLabel });
    CHECK(toAsciiDomainName("a..b", Whatwg) == std::string { "a..b" });
}

TEST_CASE("The root label of a trailing dot is an empty label under conformance only", "[text][DomainName]")
{
    CHECK(toAsciiDomainName("example.com.", Wasi) == std::string { "example.com." });
    CHECK(toAsciiDomainName("example.com.", Conformance) == std::unexpected { DomainNameError::EmptyLabel });
}

TEST_CASE("The DNS length counts the Punycode, not the input", "[text][DomainName]")
{
    // n times U+00FC is n code points, 2n bytes of UTF-8, and n + 6 bytes of ACE label.
    auto const labelOf = [](int count) {
        auto label = std::string {};
        for ([[maybe_unused]] auto const index: std::views::iota(0, count))
            label += "\xC3\xBC";
        return label + ".example";
    };
    auto const fits = toAsciiDomainName(labelOf(57), Wasi);
    REQUIRE(fits.has_value());
    CHECK(fits->find('.') == 63);
    CHECK(toAsciiDomainName(labelOf(58), Wasi) == std::unexpected { DomainNameError::LabelTooLong });
}

TEST_CASE("Each refusal names its reason", "[text][DomainName]")
{
    CHECK(toAsciiDomainName("", Wasi) == std::unexpected { DomainNameError::Empty });
    CHECK(toAsciiDomainName("", Whatwg) == std::unexpected { DomainNameError::Empty });
    CHECK(toAsciiDomainName("a\xFF", Wasi) == std::unexpected { DomainNameError::InvalidUtf8 });
    CHECK(toAsciiDomainName("a\xC0\xAF", Wasi)
          == std::unexpected { DomainNameError::InvalidUtf8 }); // overlong
    CHECK(toAsciiDomainName("a\xED\xA0\x80", Wasi)
          == std::unexpected { DomainNameError::InvalidUtf8 }); // surrogate
    CHECK(toAsciiDomainName("\xCC\x81"
                            "a.example",
                            Wasi)
          == std::unexpected { DomainNameError::LeadingMark });
    CHECK(toAsciiDomainName("a\xE2\x80\x8D"
                            "b.example",
                            Wasi)
          == std::unexpected { DomainNameError::ContextJ });
    CHECK(toAsciiDomainName("0\xC3\xA0.\xD7\x90", Wasi) == std::unexpected { DomainNameError::BidiRule });
    CHECK(toAsciiDomainName("xn--abc-.example", Wasi)
          == std::unexpected { DomainNameError::InvalidPunycode });
    CHECK(toAsciiDomainName("xn--a\xC3\xBC.example", Wasi)
          == std::unexpected { DomainNameError::InvalidPunycode });
    CHECK(toAsciiDomainName("a\xEF\xBF\xBD.example", Wasi)
          == std::unexpected { DomainNameError::DisallowedCodePoint });
    CHECK(toAsciiDomainName("-a-.example", Conformance) == std::unexpected { DomainNameError::HyphenRule });
    CHECK(toAsciiDomainName("-a-.example", Wasi) == std::string { "-a-.example" });
}

TEST_CASE("The checks that are off do not refuse", "[text][DomainName]")
{
    auto options = Wasi;
    options.bidi = Check::Off;
    options.joiners = Check::Off;
    CHECK(toAsciiDomainName("0\xC3\xA0.\xD7\x90", options).has_value());
    CHECK(toAsciiDomainName("a\xE2\x80\x8D"
                            "b.example",
                            options)
              .has_value());
}

TEST_CASE("Nontransitional processing keeps the deviation characters", "[text][DomainName]")
{
    CHECK(toAsciiDomainName("fa\xC3\x9F.de", Wasi) == std::string { "xn--fa-hia.de" });
}

TEST_CASE("The URL Standard's forbidden domain code points are refused under wasi and whatwg",
          "[text][DomainName]")
{
    using namespace std::string_view_literals;
    for (auto const name: { "a\0b.example"sv,
                            "a b.example"sv,
                            "a/b.example"sv,
                            "a:b.example"sv,
                            "a@b.example"sv,
                            "a%b.example"sv,
                            "a\x7F"
                            "b.example"sv,
                            "a\xEF\xBC\x8F"
                            "b.example"sv }) // U+FF0F FULLWIDTH SOLIDUS, mapped to '/'
    {
        INFO(std::string { name });
        CHECK(toAsciiDomainName(name, Wasi) == std::unexpected { DomainNameError::ForbiddenCodePoint });
        CHECK(toAsciiDomainName(name, Whatwg) == std::unexpected { DomainNameError::ForbiddenCodePoint });
        // UseSTD3ASCIIRules refuses them as well, as UTS #46's own reason.
        CHECK(toAsciiDomainName(name, Conformance)
              == std::unexpected { DomainNameError::DisallowedCodePoint });
    }
    CHECK(toAsciiDomainName("a-b_c.example", Wasi) == std::string { "a-b_c.example" });
}

TEST_CASE("A name that is empty after mapping is refused, never an empty success", "[text][DomainName]")
{
    // U+00AD SOFT HYPHEN and U+FE0F VARIATION SELECTOR-16 are ignored by UTS #46's mapping.
    for (auto const name: { std::string_view { "\xC2\xAD" },
                            std::string_view { "\xEF\xB8\x8F" },
                            std::string_view { "\xC2\xAD\xEF\xB8\x8F" } })
    {
        CHECK(toAsciiDomainName(name, Wasi) == std::unexpected { DomainNameError::Empty });
        CHECK(toAsciiDomainName(name, Whatwg) == std::unexpected { DomainNameError::Empty });
        CHECK(toAsciiDomainName(name, Conformance) == std::unexpected { DomainNameError::Empty });
    }
    CHECK(toAsciiDomainName("\xC2\xAD.example", Wasi) == std::unexpected { DomainNameError::EmptyLabel });
}

TEST_CASE("An input longer than its bound is refused", "[text][DomainName]")
{
    auto const huge = std::string(std::size_t { 1 } << 20U, 'a');
    CHECK(toAsciiDomainName(huge, Wasi) == std::unexpected { DomainNameError::TooLong });
    CHECK(toAsciiDomainName(huge, Whatwg) == std::unexpected { DomainNameError::TooLong });
    auto options = Wasi;
    options.maxInputBytes = 8;
    CHECK(toAsciiDomainName("a.example", options) == std::unexpected { DomainNameError::TooLong });
    CHECK(toAsciiDomainName("example", options) == std::string { "example" });
}

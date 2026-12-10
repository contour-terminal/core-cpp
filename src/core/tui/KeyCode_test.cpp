// SPDX-License-Identifier: Apache-2.0
#include <core/tui/InputEvent.hpp>
#include <core/tui/KeyCode.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdint>
#include <optional>

using namespace core::tui;

// ============================================================================
// The numbering: a typed character is never a special key (core-cpp#69)
// ============================================================================

TEST_CASE("KeyCode.no_special_key_is_a_unicode_codepoint", "[tui,keycode]")
{
    // Each range's first and last enumerator: every special key lies above U+10FFFF, so no code point
    // a user can type -- U+10001 included, which used to be Tab -- names one.
    auto const key = GENERATE(KeyCode::Enter,
                              KeyCode::Tab,
                              KeyCode::Backspace,
                              KeyCode::Delete,
                              KeyCode::F12,
                              KeyCode::CapsLock,
                              KeyCode::Kp0,
                              KeyCode::IsoLevel5Shift);
    CAPTURE(static_cast<std::uint32_t>(key));
    CHECK(static_cast<std::uint32_t>(key) > 0x10FFFF);
    CHECK_FALSE(isPrintable(key));
}

TEST_CASE("KeyCode.keyCodeFromCodepoint_never_names_a_special_key", "[tui,keycode]")
{
    auto const cp = GENERATE(char32_t { 0x10000 },
                             char32_t { 0x10001 },
                             char32_t { 0x10002 },
                             char32_t { 0x10003 },
                             char32_t { 0x10004 },
                             char32_t { 0x20000 },
                             char32_t { 0xE000 },
                             char32_t { 0xF8FF });
    CAPTURE(static_cast<std::uint32_t>(cp));
    auto const key = keyCodeFromCodepoint(cp);
    CHECK(key != KeyCode::Enter);
    CHECK(key != KeyCode::Tab);
    CHECK(key != KeyCode::Backspace);
    CHECK(key != KeyCode::Delete);
    CHECK(key != KeyCode::Escape);
    CHECK(key != KeyCode::CapsLock);
    CHECK(codepointFromKeyCode(key) == cp);
}

// ============================================================================
// isPrintable
// ============================================================================

TEST_CASE("KeyCode.isPrintable_accepts_every_printable_scalar_value", "[tui,keycode]")
{
    // ASCII, the BMP, the Private Use Area (Nerd Font and powerline glyphs live there), the planes
    // past the BMP (emoji, CJK Extension B), and the supplementary private-use planes.
    auto const cp = GENERATE(char32_t { U' ' },
                             char32_t { U'~' },
                             char32_t { 0xA0 },
                             char32_t { 0x00E9 },
                             char32_t { 0xE000 },
                             char32_t { 0xE0B0 },
                             char32_t { 0xF8FF },
                             char32_t { 0xFFFD },
                             char32_t { 0x10000 },
                             char32_t { 0x1F600 },
                             char32_t { 0x20000 },
                             char32_t { 0xF0000 },
                             char32_t { 0x10FFFD });
    CAPTURE(static_cast<std::uint32_t>(cp));
    CHECK(isPrintable(keyCodeFromCodepoint(cp)));
    CHECK(isTextProducingKey(keyCodeFromCodepoint(cp)));
}

TEST_CASE("KeyCode.isPrintable_rejects_what_is_not_a_printable_character", "[tui,keycode]")
{
    // C0 controls, DEL, C1 controls, surrogates, noncharacters, and what lies past U+10FFFF.
    auto const value = GENERATE(std::uint32_t { 0x00 },
                                std::uint32_t { 0x1F },
                                std::uint32_t { 0x7F },
                                std::uint32_t { 0x80 },
                                std::uint32_t { 0x9F },
                                std::uint32_t { 0xD800 },
                                std::uint32_t { 0xDFFF },
                                std::uint32_t { 0xFDD0 },
                                std::uint32_t { 0xFDEF },
                                std::uint32_t { 0xFFFE },
                                std::uint32_t { 0xFFFF },
                                std::uint32_t { 0x1FFFE },
                                std::uint32_t { 0x10FFFF },
                                std::uint32_t { 0x110000 });
    CAPTURE(value);
    CHECK_FALSE(isPrintable(static_cast<KeyCode>(value)));
}

// ============================================================================
// typedCodepoint(): the one answer to "what does this key type?" (core-cpp#136)
// ============================================================================

TEST_CASE("KeyEvent.typedCodepoint_is_the_character_a_text_key_carries", "[tui,keycode]")
{
    CHECK(typedCodepoint(KeyEvent { .key = keyCodeFromCodepoint(U'a'), .codepoint = U'a' }) == U'a');
    CHECK(typedCodepoint(KeyEvent { .key = KeyCode::Kp0, .codepoint = U'0' }) == U'0');
    CHECK(typedCodepoint(KeyEvent { .key = KeyCode::KpAdd, .codepoint = U'+' }) == U'+');
}

TEST_CASE("KeyEvent.typedCodepoint_is_nothing_for_a_key_that_carries_no_character", "[tui,keycode]")
{
    // A keypad digit with NumLock off: a text-producing key, but this press types nothing.
    CHECK(typedCodepoint(KeyEvent { .key = KeyCode::Kp0 }) == std::nullopt);
    CHECK(typedCodepoint(KeyEvent { .key = KeyCode::KpDecimal }) == std::nullopt);
    // A special key types nothing, whatever code point it carries.
    CHECK(typedCodepoint(KeyEvent { .key = KeyCode::Enter, .codepoint = U'\r' }) == std::nullopt);
    CHECK(typedCodepoint(KeyEvent { .key = KeyCode::Left }) == std::nullopt);
}

TEST_CASE("KeyEvent.typedCodepoint_is_nothing_for_a_shortcut", "[tui,keycode]")
{
    // Ctrl+A arrives as 'a' with Ctrl: a shortcut, not text. Alt alike. Shift still types.
    auto const a = keyCodeFromCodepoint(U'a');
    CHECK(typedCodepoint(KeyEvent { .key = a, .modifiers = Modifier::Ctrl, .codepoint = U'a' })
          == std::nullopt);
    CHECK(typedCodepoint(KeyEvent { .key = a, .modifiers = Modifier::Alt, .codepoint = U'a' })
          == std::nullopt);
    CHECK(typedCodepoint(
              KeyEvent { .key = keyCodeFromCodepoint(U'A'), .modifiers = Modifier::Shift, .codepoint = U'A' })
          == U'A');
}

// SPDX-License-Identifier: Apache-2.0
#include <core/tui/KeyBindings.hpp>
#include <core/tui/VtParser.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace core::tui;

namespace
{

/// @brief Parses a VT sequence and returns the first KeyEvent, or nullopt if none.
auto parseKey(std::string_view seq) -> std::optional<KeyEvent>
{
    auto parser = VtParser {};
    auto const events = parser.feed(seq);
    for (auto const& event: events)
        if (auto const* key = std::get_if<KeyEvent>(&event))
            return *key;
    return std::nullopt;
}

} // namespace

// ============================================================================
// CSI u (Kitty keyboard protocol) tests
// ============================================================================

TEST_CASE("VtParser.CSIu.basic_character", "[tui,vtparser]")
{
    // CSI 97 u → 'a' with no modifiers
    auto const key = parseKey("\033[97u");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.CSIu.shift_3_produces_hash", "[tui,vtparser]")
{
    // CSI 51:35;2u → Shift consumed, codepoint='#'
    auto const key = parseKey("\033[51:35;2u");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'#');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.CSIu.ctrl_shift_3", "[tui,vtparser]")
{
    // CSI 51:35;6u → Shift consumed, Ctrl remains, codepoint='#'
    auto const key = parseKey("\033[51:35;6u");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'#');
    CHECK(key->modifiers == Modifier::Ctrl);
}

TEST_CASE("VtParser.CSIu.shift_a_produces_A", "[tui,vtparser]")
{
    // CSI 97:65;2u → Shift consumed, codepoint='A'
    auto const key = parseKey("\033[97:65;2u");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'A');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.CSIu.no_shifted_key_keeps_shift", "[tui,vtparser]")
{
    // CSI 51;2u → No shifted_key, Shift preserved
    auto const key = parseKey("\033[51;2u");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'3');
    CHECK(key->modifiers == Modifier::Shift);
}

TEST_CASE("VtParser.CSIu.plain_hash_no_shift", "[tui,vtparser]")
{
    // CSI 35u → Direct '#' key (e.g., German layout), no modifiers
    auto const key = parseKey("\033[35u");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'#');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.CSIu.shifted_key_without_shift_modifier", "[tui,vtparser]")
{
    // CSI 51:35u → shifted_key present but no Shift modifier → use base key
    auto const key = parseKey("\033[51:35u");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'3');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.CSIu.three_subparams", "[tui,vtparser]")
{
    // CSI 51:35:51;2u → key=51, shifted=35, base_layout=51, Shift consumed
    auto const key = parseKey("\033[51:35:51;2u");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'#');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.CSIu.enter_with_modifier", "[tui,vtparser]")
{
    // CSI 13;2u → Shift+Enter
    auto const key = parseKey("\033[13;2u");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Enter);
    CHECK(key->modifiers == Modifier::Shift);
}

TEST_CASE("VtParser.CSIu.escape_key", "[tui,vtparser]")
{
    // CSI 27u → Escape
    auto const key = parseKey("\033[27u");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Escape);
    CHECK(key->modifiers == Modifier::None);
}

// ============================================================================
// CSI u numpad key tests
// ============================================================================

TEST_CASE("VtParser.CSIu.numpad_5_with_numlock", "[tui,vtparser]")
{
    // CSI 57404;129u → KP_5 with NumLock (modifier param 129 = 1 + 128)
    auto const key = parseKey("\033[57404;129u");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Kp5);
    CHECK(key->codepoint == U'5');
    CHECK(hasModifier(key->modifiers, Modifier::NumLock));
}

TEST_CASE("VtParser.CSIu.numpad_5_without_numlock", "[tui,vtparser]")
{
    // CSI 57404u → KP_5 without NumLock — no text character
    auto const key = parseKey("\033[57404u");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Kp5);
    CHECK(key->codepoint == 0);
}

TEST_CASE("VtParser.CSIu.numpad_0_with_numlock", "[tui,vtparser]")
{
    // CSI 57399;129u → KP_0 with NumLock
    auto const key = parseKey("\033[57399;129u");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Kp0);
    CHECK(key->codepoint == U'0');
}

TEST_CASE("VtParser.CSIu.numpad_add_no_numlock", "[tui,vtparser]")
{
    // CSI 57413u → KP_Add without NumLock — operators always produce text
    auto const key = parseKey("\033[57413u");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::KpAdd);
    CHECK(key->codepoint == U'+');
}

TEST_CASE("VtParser.CSIu.numpad_decimal_with_numlock", "[tui,vtparser]")
{
    // CSI 57409;129u → KP_Decimal with NumLock
    auto const key = parseKey("\033[57409;129u");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::KpDecimal);
    CHECK(key->codepoint == U'.');
}

TEST_CASE("VtParser.CSIu.numpad_home_no_text", "[tui,vtparser]")
{
    // CSI 57423;129u → KP_Home with NumLock — navigation keys never produce text
    auto const key = parseKey("\033[57423;129u");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::KpHome);
    CHECK(key->codepoint == 0);
}

// ============================================================================
// Focus event tests (DECSET 1004)
// ============================================================================

TEST_CASE("VtParser.focus.focus_in", "[tui,vtparser]")
{
    // CSI I → FocusEvent { .focused = true }
    auto parser = VtParser {};
    auto const events = parser.feed("\033[I");
    REQUIRE(events.size() == 1);
    auto const* fe = std::get_if<FocusEvent>(events.data());
    REQUIRE(fe != nullptr);
    CHECK(fe->focused == true);
}

TEST_CASE("VtParser.focus.focus_out", "[tui,vtparser]")
{
    // CSI O → FocusEvent { .focused = false }
    auto parser = VtParser {};
    auto const events = parser.feed("\033[O");
    REQUIRE(events.size() == 1);
    auto const* fe = std::get_if<FocusEvent>(events.data());
    REQUIRE(fe != nullptr);
    CHECK(fe->focused == false);
}

TEST_CASE("VtParser.focus.ss3_not_confused_with_focus_out", "[tui,vtparser]")
{
    // ESC O A → SS3 Up arrow (not focus-out)
    auto parser = VtParser {};
    auto const events = parser.feed("\033OA");
    REQUIRE(events.size() == 1);
    auto const* key = std::get_if<KeyEvent>(events.data());
    REQUIRE(key != nullptr);
    CHECK(key->key == KeyCode::Up);
}

TEST_CASE("VtParser.focus.focus_followed_by_key", "[tui,vtparser]")
{
    // CSI I followed by 'a' → FocusEvent then KeyEvent
    auto parser = VtParser {};
    auto const events = parser.feed("\033[Ia");
    REQUIRE(events.size() == 2);
    auto const* fe = std::get_if<FocusEvent>(events.data());
    REQUIRE(fe != nullptr);
    CHECK(fe->focused == true);
    auto const* key = std::get_if<KeyEvent>(&events[1]);
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U'a');
}

// ============================================================================
// DCS (Device Control String) tests
// ============================================================================

TEST_CASE("VtParser.DCS.basic_payload", "[tui,vtparser]")
{
    // ESC P hello ESC \ → DcsResponse { "hello" }
    auto parser = VtParser {};
    auto const events = parser.feed("\033Phello\033\\");
    REQUIRE(events.size() == 1);
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    // The header byte 'h' transitions to body, so payload includes everything from header start.
    // DcsEntry collects params (none here), 'h' is the final byte → body collects "ello"
    // Full payload: "hello" (the 'h' is the DCS final byte, then "ello" is the body)
    CHECK(dcs->payload == "hello");
}

TEST_CASE("VtParser.DCS.empty_body", "[tui,vtparser]")
{
    // ESC P b ESC \ → DcsResponse with just the final byte 'b' as payload
    auto parser = VtParser {};
    auto const events = parser.feed("\033Pb\033\\");
    REQUIRE(events.size() == 1);
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    CHECK(dcs->payload == "b");
}

TEST_CASE("VtParser.DCS.semantic_block_token_response", "[tui,vtparser]")
{
    // DCS token response: ESC P > 2034 ; 1 b TOKEN_DATA ESC backslash
    auto parser = VtParser {};
    auto const events = parser.feed("\033P>2034;1b41394;50132;58870;1816\033\\");
    REQUIRE(events.size() == 1);
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    CHECK(dcs->payload == ">2034;1b41394;50132;58870;1816");
}

TEST_CASE("VtParser.DCS.query_success_json", "[tui,vtparser]")
{
    // DCS query success: ESC P > 1 b {JSON} ST
    auto const* const json =
        R"({"version":1,"command":"ls","output":"file.txt\n","exitCode":0,"finished":true})";
    auto const seq = std::string("\033P>1b") + json + "\033\\";
    auto parser = VtParser {};
    auto const events = parser.feed(seq);
    REQUIRE(events.size() == 1);
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    auto const expectedPayload = std::string(">1b") + json;
    CHECK(dcs->payload == expectedPayload);
}

TEST_CASE("VtParser.DCS.error_status_no_data", "[tui,vtparser]")
{
    // DCS status 0 (no data): ESC P > 0 b ST
    auto parser = VtParser {};
    auto const events = parser.feed("\033P>0b\033\\");
    REQUIRE(events.size() == 1);
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    CHECK(dcs->payload == ">0b");
}

TEST_CASE("VtParser.DCS.error_status_auth_required", "[tui,vtparser]")
{
    // DCS status 2 (auth required): ESC P > 2 b ST
    auto parser = VtParser {};
    auto const events = parser.feed("\033P>2b\033\\");
    REQUIRE(events.size() == 1);
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    CHECK(dcs->payload == ">2b");
}

TEST_CASE("VtParser.DCS.followed_by_normal_input", "[tui,vtparser]")
{
    // DCS followed by normal key input — state recovery to Ground
    auto parser = VtParser {};
    auto const events = parser.feed("\033Phello\033\\abc");
    REQUIRE(events.size() == 4); // DcsResponse + 3 KeyEvents
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    CHECK(dcs->payload == "hello");
    // Verify subsequent keys parsed correctly
    auto const* keyA = std::get_if<KeyEvent>(&events[1]);
    REQUIRE(keyA != nullptr);
    CHECK(keyA->codepoint == U'a');
    auto const* keyB = std::get_if<KeyEvent>(&events[2]);
    REQUIRE(keyB != nullptr);
    CHECK(keyB->codepoint == U'b');
    auto const* keyC = std::get_if<KeyEvent>(&events[3]);
    REQUIRE(keyC != nullptr);
    CHECK(keyC->codepoint == U'c');
}

TEST_CASE("VtParser.DCS.incremental_feed", "[tui,vtparser]")
{
    // Feed DCS in multiple chunks
    auto parser = VtParser {};
    auto events = parser.feed("\033P>1b");
    CHECK(events.empty()); // Not complete yet
    events = parser.feed("payload");
    CHECK(events.empty()); // Still collecting
    events = parser.feed("\033\\");
    REQUIRE(events.size() == 1);
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    CHECK(dcs->payload == ">1bpayload");
}

// ============================================================================
// Win32 input mode (CSI Vk;Sc;Uc;Kd;Cs;Rc _) tests
// ============================================================================

TEST_CASE("VtParser.Win32Input.basic_printable_a", "[tui,vtparser]")
{
    // VK_A=0x41, SC=0x1E, UC='a'=97, Kd=1, CS=0, Rc=1
    auto const key = parseKey("\033[65;30;97;1;0;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.keyup_ignored", "[tui,vtparser]")
{
    // Kd=0 → key-up, should be ignored
    auto parser = VtParser {};
    auto const events = parser.feed("\033[65;30;97;0;0;1_");
    CHECK(events.empty());
}

TEST_CASE("VtParser.Win32Input.ctrl_space", "[tui,vtparser]")
{
    // VK_SPACE=0x20, UC=0 (NUL due to Ctrl), CS=LEFT_CTRL(0x08)
    auto const key = parseKey("\033[32;57;0;1;8;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U' ');
    CHECK(key->modifiers == Modifier::Ctrl);
}

TEST_CASE("VtParser.Win32Input.ctrl_backspace", "[tui,vtparser]")
{
    // VK_BACK=0x08, CS=LEFT_CTRL(0x08)
    auto const key = parseKey("\033[8;14;127;1;8;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Backspace);
    CHECK(key->modifiers == Modifier::Ctrl);
}

TEST_CASE("VtParser.Win32Input.ctrl_left_arrow", "[tui,vtparser]")
{
    // VK_LEFT=0x25, CS=LEFT_CTRL(0x08)
    auto const key = parseKey("\033[37;75;0;1;8;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Left);
    CHECK(key->modifiers == Modifier::Ctrl);
}

TEST_CASE("VtParser.Win32Input.f5_no_modifiers", "[tui,vtparser]")
{
    // VK_F5=0x74
    auto const key = parseKey("\033[116;63;0;1;0;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::F5);
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.shift_alt_enter", "[tui,vtparser]")
{
    // VK_RETURN=0x0D, CS=SHIFT(0x10)|LEFT_ALT(0x02)=0x12
    auto const key = parseKey("\033[13;28;13;1;18;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Enter);
    CHECK(key->modifiers == (Modifier::Shift | Modifier::Alt));
}

TEST_CASE("VtParser.Win32Input.modifier_only_ctrl_filtered", "[tui,vtparser]")
{
    // VK_CONTROL=0x11 (bare Ctrl press) — should be filtered
    auto parser = VtParser {};
    auto const events = parser.feed("\033[17;29;0;1;8;1_");
    CHECK(events.empty());
}

TEST_CASE("VtParser.Win32Input.modifier_only_shift_filtered", "[tui,vtparser]")
{
    // VK_SHIFT=0x10 (bare Shift press) — should be filtered
    auto parser = VtParser {};
    auto const events = parser.feed("\033[16;42;0;1;16;1_");
    CHECK(events.empty());
}

TEST_CASE("VtParser.Win32Input.ctrl_a", "[tui,vtparser]")
{
    // VK_A=0x41, CS=LEFT_CTRL(0x08) → key='a', Ctrl
    auto const key = parseKey("\033[65;30;1;1;8;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(key->modifiers == Modifier::Ctrl);
}

TEST_CASE("VtParser.Win32Input.digit_3", "[tui,vtparser]")
{
    // VK '3'=0x33, UC='3'=51, no modifiers
    auto const key = parseKey("\033[51;4;51;1;0;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'3');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.shift_9_parenthesis", "[tui,vtparser]")
{
    // Shift+9 on US layout: VK '9'=0x39=57, UC='('=40, CS=SHIFT(0x10)=16
    auto const key = parseKey("\033[57;10;40;1;16;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'(');
    CHECK(key->key == KeyCode { U'(' });
}

TEST_CASE("VtParser.Win32Input.shift_0_parenthesis", "[tui,vtparser]")
{
    // Shift+0 on US layout: VK '0'=0x30=48, UC=')'=41, CS=SHIFT(0x10)=16
    auto const key = parseKey("\033[48;11;41;1;16;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U')');
    CHECK(key->key == KeyCode { U')' });
}

TEST_CASE("VtParser.Win32Input.shift_1_exclamation", "[tui,vtparser]")
{
    // Shift+1 on US layout: VK '1'=0x31=49, UC='!'=33, CS=SHIFT(0x10)=16
    auto const key = parseKey("\033[49;2;33;1;16;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'!');
    CHECK(key->key == KeyCode { U'!' });
}

TEST_CASE("VtParser.Win32Input.optional_params_with_defaults", "[tui,vtparser]")
{
    // 4 params: Vk=65(A), Sc=30, Uc=97('a'), Kd=1 — Cs defaults to 0, Rc defaults to 1
    auto const key = parseKey("\033[65;30;97;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.zero_params_ignored", "[tui,vtparser]")
{
    // Zero params (just the final byte) — empty, should be ignored
    auto parser = VtParser {};
    auto const events = parser.feed("\033[_");
    CHECK(events.empty());
}

TEST_CASE("VtParser.Win32Input.three_params_keyup_default", "[tui,vtparser]")
{
    // 3 params: Vk=65, Sc=30, Uc=97 — Kd defaults to 0 (key-up), filtered
    auto parser = VtParser {};
    auto const events = parser.feed("\033[65;30;97_");
    CHECK(events.empty());
}

TEST_CASE("VtParser.Win32Input.followed_by_normal_input", "[tui,vtparser]")
{
    // Win32 input sequence followed by normal 'x' — state recovery
    auto parser = VtParser {};
    auto const events = parser.feed("\033[65;30;97;1;0;1_x");
    REQUIRE(events.size() == 2);
    auto const* key1 = std::get_if<KeyEvent>(events.data());
    REQUIRE(key1 != nullptr);
    CHECK(key1->codepoint == U'a');
    auto const* key2 = std::get_if<KeyEvent>(&events[1]);
    REQUIRE(key2 != nullptr);
    CHECK(key2->codepoint == U'x');
}

TEST_CASE("VtParser.Win32Input.capslock_numlock_modifiers", "[tui,vtparser]")
{
    // VK_A, CS=CAPSLOCK(0x80)|NUMLOCK(0x20)=0xA0
    auto const key = parseKey("\033[65;30;65;1;160;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(hasModifier(key->modifiers, Modifier::CapsLock));
    CHECK(hasModifier(key->modifiers, Modifier::NumLock));
}

TEST_CASE("VtParser.Win32Input.shift_a", "[tui,vtparser]")
{
    // VK_A=0x41, UC='A'=65, CS=SHIFT(0x10) → key='a', Shift
    auto const key = parseKey("\033[65;30;65;1;16;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(key->modifiers == Modifier::Shift);
}

TEST_CASE("VtParser.Win32Input.altgr_suppresses_ctrl_alt", "[tui,vtparser]")
{
    // AltGr sends RightAlt(0x01)|LeftCtrl(0x08)=0x09. Should produce no Alt/Ctrl modifiers.
    // VK_E=0x45, UC=U+20AC '€' (8364 decimal) — AltGr+E on German keyboard.
    // The handler should emit the composed Unicode character from unicodeChar, not the base letter.
    auto const key = parseKey("\033[69;18;8364;1;9;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'\u20AC'); // Euro sign '€'
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.left_win_produces_super", "[tui,vtparser]")
{
    // VK_A=0x41, CS=LeftWin(0x0400) → Super modifier
    auto const key = parseKey("\033[65;30;97;1;1024;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(hasModifier(key->modifiers, Modifier::Super));
}

TEST_CASE("VtParser.Win32Input.right_win_produces_super", "[tui,vtparser]")
{
    // VK_A=0x41, CS=RightWin(0x0200) → Super modifier
    auto const key = parseKey("\033[65;30;97;1;512;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(hasModifier(key->modifiers, Modifier::Super));
}

TEST_CASE("VtParser.Win32Input.win_ctrl_combo", "[tui,vtparser]")
{
    // VK_A=0x41, CS=LeftWin(0x0400)|LeftCtrl(0x0008)=0x0408=1032
    auto const key = parseKey("\033[65;30;97;1;1032;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'a');
    CHECK(hasModifier(key->modifiers, Modifier::Super));
    CHECK(hasModifier(key->modifiers, Modifier::Ctrl));
}

TEST_CASE("VtParser.Win32Input.altgr_with_extra_modifiers", "[tui,vtparser]")
{
    // AltGr(RightAlt|LeftCtrl) with LeftAlt also set: 0x01|0x08|0x02=0x0B=11
    // Reference only checks RightAlt && LeftCtrl → still AltGr.
    // VK_E=0x45, UC=U+20AC '€'
    auto const key = parseKey("\033[69;18;8364;1;11;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'\u20AC');
    // AltGr suppresses Alt+Ctrl, so no modifiers expected
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.numpad_5", "[tui,vtparser]")
{
    // VK_NUMPAD5=0x65=101, no modifiers (no NumLock)
    auto const key = parseKey("\033[101;76;53;1;0;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Kp5);
    CHECK(key->modifiers == Modifier::None);
    CHECK(key->codepoint == 0);
}

TEST_CASE("VtParser.Win32Input.ctrl_numpad_0", "[tui,vtparser]")
{
    // VK_NUMPAD0=0x60=96, CS=LeftCtrl(0x08), no NumLock
    auto const key = parseKey("\033[96;82;48;1;8;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Kp0);
    CHECK(key->modifiers == Modifier::Ctrl);
    CHECK(key->codepoint == 0);
}

TEST_CASE("VtParser.Win32Input.numpad_multiply", "[tui,vtparser]")
{
    // VK_MULTIPLY=0x6A=106, no NumLock — operators always produce text
    auto const key = parseKey("\033[106;55;42;1;0;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::KpMultiply);
    CHECK(key->modifiers == Modifier::None);
    CHECK(key->codepoint == U'*');
}

TEST_CASE("VtParser.Win32Input.numpad_5_with_numlock", "[tui,vtparser]")
{
    // VK_NUMPAD5=0x65=101, UC=53 ('5'), CS=NumLock(0x20)
    auto const key = parseKey("\033[101;76;53;1;32;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Kp5);
    CHECK(key->codepoint == U'5');
    CHECK(hasModifier(key->modifiers, Modifier::NumLock));
}

TEST_CASE("VtParser.Win32Input.numpad_add_always_text", "[tui,vtparser]")
{
    // VK_ADD=0x6B=107, UC=43 ('+'), CS=0 — operators always produce text
    auto const key = parseKey("\033[107;78;43;1;0;1_");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::KpAdd);
    CHECK(key->codepoint == U'+');
}

TEST_CASE("VtParser.Win32Input.numpad_key_ignores_a_reported_character_that_is_not_printable",
          "[tui,vtparser]")
{
    // VK_ADD with a reported DEL, and with 1114112 (past U+10FFFF): neither is a character, so the
    // key types its own '+' rather than a raw DEL byte or an unencodable value.
    auto const seq = GENERATE(std::string_view { "\033[107;78;127;1;0;1_" },
                              std::string_view { "\033[107;78;1114112;1;0;1_" });
    CAPTURE(seq);
    auto const key = parseKey(seq);
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::KpAdd);
    CHECK(key->codepoint == U'+');
}

TEST_CASE("VtParser.Win32Input.altgr_digit_composed", "[tui,vtparser]")
{
    // AltGr+2 on German keyboard: VK '2'=0x32=50, UC=U+00B2 '²'=178,
    // CS=RightAlt(0x01)|LeftCtrl(0x08)=0x09 (AltGr)
    auto const key = parseKey("\033[50;3;178;1;9;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'\u00B2'); // superscript 2 '²'
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.unicode_fallback_semicolon", "[tui,vtparser]")
{
    // VK_OEM_1=0xBA=186 (';:' key on US layout), UC=';'=59, no modifiers.
    // Not A-Z, not 0-9, not a special key — falls through to unicodeChar >= 32 path.
    auto const key = parseKey("\033[186;39;59;1;0;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U';');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.space_no_modifiers", "[tui,vtparser]")
{
    // VK_SPACE=0x20, UC=' '=32, no modifiers
    auto const key = parseKey("\033[32;57;32;1;0;1_");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U' ');
    CHECK(key->modifiers == Modifier::None);
}

TEST_CASE("VtParser.Win32Input.single_param_vk_zero", "[tui,vtparser]")
{
    // Single param Vk=0 — Kd defaults to 0 (key-up), should be filtered
    auto parser = VtParser {};
    auto const events = parser.feed("\033[0_");
    CHECK(events.empty());
}

// ============================================================================
// DECRQM (DEC Request Mode) response tests
// ============================================================================

TEST_CASE("VtParser.DECRQM.mode_set", "[tui,vtparser]")
{
    // CSI ? 2034 ; 1 $ y → DecModeReport { 2034, 1 }
    auto parser = VtParser {};
    auto const events = parser.feed("\033[?2034;1$y");
    REQUIRE(events.size() == 1);
    auto const* report = std::get_if<DecModeReport>(events.data());
    REQUIRE(report != nullptr);
    CHECK(report->mode == 2034);
    CHECK(report->status == 1);
}

TEST_CASE("VtParser.DECRQM.mode_not_recognized", "[tui,vtparser]")
{
    // CSI ? 2034 ; 0 $ y → DecModeReport { 2034, 0 }
    auto parser = VtParser {};
    auto const events = parser.feed("\033[?2034;0$y");
    REQUIRE(events.size() == 1);
    auto const* report = std::get_if<DecModeReport>(events.data());
    REQUIRE(report != nullptr);
    CHECK(report->mode == 2034);
    CHECK(report->status == 0);
}

TEST_CASE("VtParser.DECRQM.mode_reset", "[tui,vtparser]")
{
    // CSI ? 2034 ; 2 $ y → DecModeReport { 2034, 2 }
    auto parser = VtParser {};
    auto const events = parser.feed("\033[?2034;2$y");
    REQUIRE(events.size() == 1);
    auto const* report = std::get_if<DecModeReport>(events.data());
    REQUIRE(report != nullptr);
    CHECK(report->mode == 2034);
    CHECK(report->status == 2);
}

TEST_CASE("VtParser.DECRQM.different_mode", "[tui,vtparser]")
{
    // CSI ? 1004 ; 1 $ y → DecModeReport { 1004, 1 } (focus reporting set)
    auto parser = VtParser {};
    auto const events = parser.feed("\033[?1004;1$y");
    REQUIRE(events.size() == 1);
    auto const* report = std::get_if<DecModeReport>(events.data());
    REQUIRE(report != nullptr);
    CHECK(report->mode == 1004);
    CHECK(report->status == 1);
}

// ============================================================================
// Bracketed paste tests
// ============================================================================

TEST_CASE("VtParser.Paste.basic_text", "[tui,vtparser]")
{
    // Basic bracketed paste: ESC[200~ text ESC[201~
    auto parser = VtParser {};
    auto const events = parser.feed("\033[200~hello world\033[201~");
    REQUIRE(events.size() == 1);
    auto const* paste = std::get_if<PasteEvent>(events.data());
    REQUIRE(paste != nullptr);
    CHECK(paste->text == "hello world");
}

TEST_CASE("VtParser.Paste.multiline_raw_newlines", "[tui,vtparser]")
{
    // Multi-line paste with raw newlines (no Win32 input mode sequences)
    auto parser = VtParser {};
    auto const events = parser.feed("\033[200~line1\nline2\nline3\033[201~");
    REQUIRE(events.size() == 1);
    auto const* paste = std::get_if<PasteEvent>(events.data());
    REQUIRE(paste != nullptr);
    CHECK(paste->text == "line1\nline2\nline3");
}

TEST_CASE("VtParser.Paste.win32_enter_key_replaced_with_newline", "[tui,vtparser]")
{
    // Windows Terminal sends Enter as Win32 input mode sequences inside bracketed paste.
    // Key-down: CSI 13;28;13;1;0;1 _ → should become '\n'
    // Key-up:   CSI 13;28;13;0;0;1 _ → should be stripped
    auto parser = VtParser {};
    auto const events = parser.feed("\033[200~"
                                    "let name = \"world\""
                                    "\033[13;28;13;1;0;1_" // Enter key-down
                                    "\033[13;28;13;0;0;1_" // Enter key-up
                                    "println $\"Hello, {name}!\""
                                    "\033[201~");
    REQUIRE(events.size() == 1);
    auto const* paste = std::get_if<PasteEvent>(events.data());
    REQUIRE(paste != nullptr);
    CHECK(paste->text == "let name = \"world\"\nprintln $\"Hello, {name}!\"");
}

TEST_CASE("VtParser.Paste.win32_keyup_events_stripped", "[tui,vtparser]")
{
    // Key-up events (Kd=0) within paste should be silently removed
    auto parser = VtParser {};
    auto const events = parser.feed("\033[200~"
                                    "abc"
                                    "\033[65;30;97;0;0;1_" // 'a' key-up (Kd=0)
                                    "def"
                                    "\033[201~");
    REQUIRE(events.size() == 1);
    auto const* paste = std::get_if<PasteEvent>(events.data());
    REQUIRE(paste != nullptr);
    CHECK(paste->text == "abcdef");
}

TEST_CASE("VtParser.Paste.win32_modifier_only_stripped", "[tui,vtparser]")
{
    // Modifier-only keys (unicodeChar=0) within paste should be silently removed
    auto parser = VtParser {};
    auto const events = parser.feed("\033[200~"
                                    "text"
                                    "\033[16;42;0;1;0;1_" // Shift key-down (Vk=0x10, Uc=0)
                                    "\033[201~");
    REQUIRE(events.size() == 1);
    auto const* paste = std::get_if<PasteEvent>(events.data());
    REQUIRE(paste != nullptr);
    CHECK(paste->text == "text");
}

TEST_CASE("VtParser.Paste.win32_printable_chars_replaced", "[tui,vtparser]")
{
    // Win32 input mode sequences for printable chars should be replaced with the character
    auto parser = VtParser {};
    auto const events = parser.feed("\033[200~"
                                    "before"
                                    "\033[9;15;9;1;0;1_" // Tab key-down (Vk=9, Uc=9)
                                    "after"
                                    "\033[201~");
    REQUIRE(events.size() == 1);
    auto const* paste = std::get_if<PasteEvent>(events.data());
    REQUIRE(paste != nullptr);
    CHECK(paste->text == "before\tafter");
}

namespace
{

/// The one PasteEvent's text for a bracketed paste of @p body, or nullopt if no such event came.
auto pasteText(std::string_view body) -> std::optional<std::string>
{
    auto parser = VtParser {};
    auto const events = parser.feed(std::format("\033[200~{}\033[201~", body));
    if (events.size() != 1)
        return std::nullopt;
    if (auto const* paste = std::get_if<PasteEvent>(events.data()))
        return paste->text;
    return std::nullopt;
}

} // namespace

TEST_CASE("VtParser.Paste.win32_characters_past_ascii_arrive_as_utf8", "[tui,vtparser]")
{
    // A Win32 sequence reports one UTF-16 code unit. Each used to become its low byte: U+00E9 a lone
    // 0xE9, U+20AC 0xAC, and U+1F600 two garbled bytes from its surrogates (core-cpp#137).
    auto const text = pasteText("\033[0;0;233;1;0;1_"   // U+00E9 key-down
                                "\033[0;0;233;0;0;1_"   // its key-up
                                "\033[0;0;8364;1;0;1_"  // U+20AC
                                "\033[0;0;55357;1;0;1_" // U+1F600: high surrogate 0xD83D
                                "\033[0;0;55357;0;0;1_" // its key-up, between the two halves
                                "\033[0;0;56832;1;0;1_" // low surrogate 0xDE00
                                "\033[0;0;56832;0;0;1_");
    CHECK(text
          == "\xC3\xA9"
             "\xE2\x82\xAC"
             "\xF0\x9F\x98\x80");
}

TEST_CASE("VtParser.Paste.literal_bytes_around_win32_sequences_are_kept_as_they_are", "[tui,vtparser]")
{
    // Literal UTF-8 in the paste is copied byte for byte, in order with what the sequences decode to:
    // not passed through the UTF-16 converter as if each byte were a code unit.
    CHECK(pasteText("\xC3\xA9\033[0;0;8364;1;0;1_\xC3\xA9") == "\xC3\xA9\xE2\x82\xAC\xC3\xA9");
}

TEST_CASE("VtParser.Paste.win32_unpaired_surrogate_becomes_the_replacement_character", "[tui,vtparser]")
{
    // As detail::Utf16ToUtf8 does: a surrogate with no partner is U+FFFD, so what the Win32
    // sequences decode to is valid UTF-8 and the user sees that a character was lost. (Outside a
    // paste, a key event's unpaired half is dropped instead, by pairWin32Surrogate: a key press
    // should not type a replacement character.)
    auto constexpr Replacement = std::string_view { "\xEF\xBF\xBD" };
    // A low surrogate with no high one before it.
    CHECK(pasteText("\033[0;0;56832;1;0;1_x") == std::format("{}x", Replacement));
    // A high surrogate followed by literal text, by another key, or by the end of the paste.
    CHECK(pasteText("\033[0;0;55357;1;0;1_x") == std::format("{}x", Replacement));
    CHECK(pasteText("\033[0;0;55357;1;0;1_\033[0;0;97;1;0;1_") == std::format("{}a", Replacement));
    CHECK(pasteText("\033[0;0;55357;1;0;1_\033[13;28;13;1;0;1_") == std::format("{}\n", Replacement));
    CHECK(pasteText("x\033[0;0;55357;1;0;1_") == std::format("x{}", Replacement));
    // A reported value that is no UTF-16 code unit at all.
    CHECK(pasteText("\033[0;0;65536;1;0;1_") == Replacement);
}

// ============================================================================
// Bounded buffers
//
// Every byte here comes from stdin, which is untrusted. Each of the three
// sequence buffers used to grow for as long as bytes arrived without the
// terminator that ends the sequence, and timeout() resolves only a bare Escape,
// so nothing else brought the parser back to Ground either.
// ============================================================================

TEST_CASE("VtParser.Paste.a_paste_of_exactly_the_cap_ends_at_its_terminator", "[tui,vtparser]")
{
    auto parser = VtParser {};
    CHECK(parser.feed("\033[200~").empty());
    CHECK(parser.feed(std::string(VtParser::MaxPasteLength, 'x')).empty());

    // The terminator's own bytes pass through the same buffer as the paste, so the cap reserves
    // room for them: the largest paste the cap names is delivered whole, not cut five bytes into
    // the ESC[201~ that ends it.
    auto const events = parser.feed("\033[201~");
    REQUIRE(events.size() == 1);
    auto const* paste = std::get_if<PasteEvent>(events.data());
    REQUIRE(paste != nullptr);
    CHECK(paste->text == std::string(VtParser::MaxPasteLength, 'x'));
}

TEST_CASE("VtParser.Paste.a_paste_past_the_cap_is_emitted_and_ends", "[tui,vtparser]")
{
    auto parser = VtParser {};
    CHECK(parser.feed("\033[200~").empty());

    // One byte past what the buffer may hold, which is the cap plus the terminator's room. The
    // collected text is emitted rather than dropped -- it is the user's own paste -- and the
    // parser returns to Ground.
    static constexpr auto PastTheBuffer =
        VtParser::MaxPasteLength + std::string_view { "\033[201~" }.size() + 1;
    auto events = parser.feed(std::string(PastTheBuffer, 'x'));
    REQUIRE(events.size() == 1);
    auto const* paste = std::get_if<PasteEvent>(events.data());
    REQUIRE(paste != nullptr);
    CHECK(paste->text.size() == PastTheBuffer);

    // In Ground, so the next byte is a keystroke. Without the cap the parser was still in
    // PasteBody and this byte joined a buffer nothing would ever close.
    events = parser.feed("a");
    REQUIRE(events.size() == 1);
    auto const* key = std::get_if<KeyEvent>(events.data());
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U'a');
}

TEST_CASE("VtParser.Csi.a_parameter_string_past_the_cap_is_abandoned", "[tui,vtparser]")
{
    auto parser = VtParser {};

    // A CSI whose final byte never arrives: digits accumulate until the cap, and the sequence is
    // then dropped -- a parameter list this long is malformed and has nothing worth emitting.
    CHECK(parser.feed("\033[" + std::string(VtParser::MaxCsiParamLength + 1, '1')).empty());

    auto const events = parser.feed("a");
    REQUIRE(events.size() == 1);
    auto const* key = std::get_if<KeyEvent>(events.data());
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U'a');
}

TEST_CASE("VtParser.Dcs.a_payload_of_exactly_the_cap_ends_at_its_terminator", "[tui,vtparser]")
{
    auto parser = VtParser {};
    CHECK(parser.feed("\033P" + std::string(VtParser::MaxDcsLength, 'x')).empty());

    // As for a paste: the ST passes through the payload's buffer, and its room is reserved above
    // the cap, so a payload of exactly the cap is answered rather than abandoned one byte into
    // the ESC \ that ends it.
    auto const events = parser.feed("\033\\");
    REQUIRE(events.size() == 1);
    auto const* dcs = std::get_if<DcsResponse>(events.data());
    REQUIRE(dcs != nullptr);
    CHECK(dcs->payload.size() == VtParser::MaxDcsLength);
}

TEST_CASE("VtParser.Dcs.a_payload_past_the_cap_is_abandoned", "[tui,vtparser]")
{
    auto parser = VtParser {};

    // ESC P, then a body whose ST never arrives, one byte past what the buffer may hold (the cap
    // plus the ST's room). The first byte is the header's final byte and the rest is payload, all
    // in the one buffer the cap bounds.
    CHECK(parser.feed("\033P" + std::string(VtParser::MaxDcsLength + 3, 'x')).empty());

    auto const events = parser.feed("a");
    REQUIRE(events.size() == 1);
    auto const* key = std::get_if<KeyEvent>(events.data());
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U'a');
}

// ============================================================================
// Alt+Backspace (core-cpp#21)
// ============================================================================

TEST_CASE("VtParser.Escape.alt_backspace_is_one_key_not_escape_then_backspace", "[tui,vtparser]")
{
    // xterm, VTE, iTerm and Alacritty send Alt+Backspace as ESC DEL, and Alt+Ctrl+H as ESC BS.
    // Read as "Escape, then reprocess", each became a bare Escape -- a modal's cancel -- followed by
    // a plain Backspace.
    auto const spelling = GENERATE(std::string_view { "\x1b\x7f" }, std::string_view { "\x1b\b" });
    CAPTURE(spelling);
    auto parser = VtParser {};
    auto const events = parser.feed(spelling);
    REQUIRE(events.size() == 1);
    auto const* key = std::get_if<KeyEvent>(events.data());
    REQUIRE(key != nullptr);
    CHECK(key->key == KeyCode::Backspace);
    CHECK(key->modifiers == Modifier::Alt);
}

TEST_CASE("VtParser.Escape.alt_backspace_reaches_its_default_binding", "[tui,vtparser]")
{
    auto const key = parseKey("\x1b\x7f");
    REQUIRE(key.has_value());
    CHECK(KeyBindings::defaults().lookup(*key) == EditAction::DeleteBigWordBackward);
}

// ============================================================================
// UTF-8 validation (core-cpp#20)
// ============================================================================

TEST_CASE("VtParser.Win32Input.a_surrogate_pair_is_one_codepoint", "[tui,vtparser]")
{
    // In Win32 input mode the console reports U+1F600 as two key events, one per UTF-16 surrogate,
    // each its own CSI Vk;Sc;Uc;Kd;Cs;Rc _ -- the same split core-cpp#20 fixed for plain console
    // records, one layer up. Each half on its own is not a character.
    auto const high = std::string_view { "\x1b[0;0;55357;1;0;1_" };
    auto const low = std::string_view { "\x1b[0;0;56832;1;0;1_" };

    SECTION("in one read")
    {
        auto parser = VtParser {};
        auto const events = parser.feed(std::string { high } + std::string { low });
        REQUIRE(events.size() == 1);
        auto const* key = std::get_if<KeyEvent>(events.data());
        REQUIRE(key != nullptr);
        CHECK(key->codepoint == U'\U0001F600');
    }

    SECTION("across two reads, with the high half's key-up between them")
    {
        auto parser = VtParser {};
        CHECK(parser.feed(high).empty());
        CHECK(parser.feed("\x1b[0;0;55357;0;0;1_").empty());
        auto const events = parser.feed(low);
        REQUIRE(events.size() == 1);
        auto const* key = std::get_if<KeyEvent>(events.data());
        REQUIRE(key != nullptr);
        CHECK(key->codepoint == U'\U0001F600');
    }

    SECTION("a half that cannot be paired is dropped, and what follows is itself")
    {
        auto parser = VtParser {};
        CHECK(parser.feed(low).empty());
        auto const events = parser.feed(std::string { high } + "\x1b[65;30;97;1;0;1_");
        REQUIRE(events.size() == 1);
        auto const* key = std::get_if<KeyEvent>(events.data());
        REQUIRE(key != nullptr);
        CHECK(key->codepoint == U'a');
    }

    SECTION("a bracketed paste between the two halves drops the held half (core-cpp#142)")
    {
        // The paste is its own input; a high half typed before it does not pair with a low half typed
        // after it, which would make a character nobody typed.
        auto parser = VtParser {};
        CHECK(parser.feed(high).empty());
        auto const pasted = parser.feed("\x1b[200~abc\x1b[201~");
        REQUIRE(pasted.size() == 1);
        auto const* paste = std::get_if<PasteEvent>(pasted.data());
        REQUIRE(paste != nullptr);
        CHECK(paste->text == "abc");
        CHECK(parser.feed(low).empty());
    }
}

TEST_CASE("VtParser.Win32Input.user_input_between_the_halves_drops_the_held_one", "[tui,vtparser]")
{
    // core-cpp#144: a high half typed before any other user input -- a key of any encoding, the mouse, a
    // focus change -- does not pair with a low half typed after it, which would make a character nobody
    // typed. The input in between is itself, and the low half then types nothing.
    auto const high = std::string { "\x1b[0;0;55357;1;0;1_" };
    auto const low = std::string { "\x1b[0;0;56832;1;0;1_" };
    struct Between
    {
        std::string_view name;
        std::string_view bytes;
    };
    for (auto const& [name, bytes]: std::to_array<Between>({ { "a plain ASCII key", "a" },
                                                             { "a UTF-8 character", "\xC3\xA9" },
                                                             { "Alt and a key",
                                                               "\x1b"
                                                               "a" },
                                                             { "an SS3 key", "\x1bOP" },
                                                             { "a legacy CSI key", "\x1b[2~" },
                                                             { "a Kitty CSI u key", "\x1b[97u" },
                                                             { "an SGR mouse report", "\x1b[<0;1;1M" },
                                                             { "a focus change", "\x1b[I" } }))
    {
        INFO(name);
        auto parser = VtParser {};
        CHECK(parser.feed(high).empty());
        CHECK_FALSE(parser.feed(std::string { bytes }).empty());
        CHECK(parser.feed(low).empty());
    }
}

TEST_CASE("VtParser.Win32Input.a_bare_escape_between_the_halves_drops_the_held_one", "[tui,vtparser]")
{
    // A lone ESC is resolved as the Escape key by timeout(), not by feed(): it drops the held half too.
    auto parser = VtParser {};
    CHECK(parser.feed("\x1b[0;0;55357;1;0;1_").empty());
    CHECK(parser.feed("\x1b").empty());
    auto const escape = parser.timeout();
    REQUIRE(escape.size() == 1);
    CHECK(std::get_if<KeyEvent>(escape.data()) != nullptr);
    CHECK(parser.feed("\x1b[0;0;56832;1;0;1_").empty());
}

TEST_CASE("VtParser.Win32Input.a_terminal_reply_between_the_halves_keeps_the_held_one", "[tui,vtparser]")
{
    // A terminal's reply is not typed input: one that lands between the two halves of a real keystroke must
    // not drop the character.
    auto parser = VtParser {};
    CHECK(parser.feed("\x1b[0;0;55357;1;0;1_").empty());
    auto const reply = parser.feed("\x1b[12;34R");
    REQUIRE(reply.size() == 1);
    CHECK(std::holds_alternative<CursorPositionReport>(reply.front()));
    auto const events = parser.feed("\x1b[0;0;56832;1;0;1_");
    REQUIRE(events.size() == 1);
    auto const* key = std::get_if<KeyEvent>(events.data());
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U'\U0001F600');
}

TEST_CASE("VtParser.Utf8.a_four_byte_sequence_is_one_codepoint", "[tui,vtparser]")
{
    auto const key = parseKey("\xF0\x9F\x98\x80");
    REQUIRE(key.has_value());
    CHECK(key->codepoint == U'\U0001F600');
}

TEST_CASE("VtParser.Utf8.a_typed_codepoint_is_never_a_special_key", "[tui,vtparser]")
{
    // U+10001 used to be KeyCode::Tab by its value, U+10000 Enter, U+10002 Backspace, U+10003 Delete
    // (core-cpp#69). A typed character is reported as itself, whatever its code point.
    auto const [utf8, cp] =
        GENERATE(std::pair { std::string_view { "\xF0\x90\x80\x80" }, char32_t { 0x10000 } },
                 std::pair { std::string_view { "\xF0\x90\x80\x81" }, char32_t { 0x10001 } },
                 std::pair { std::string_view { "\xF0\x90\x80\x82" }, char32_t { 0x10002 } },
                 std::pair { std::string_view { "\xF0\x90\x80\x83" }, char32_t { 0x10003 } },
                 std::pair { std::string_view { "\xF0\x9F\x98\x80" }, char32_t { 0x1F600 } },
                 std::pair { std::string_view { "\xEE\x82\xB0" }, char32_t { 0xE0B0 } });
    CAPTURE(static_cast<std::uint32_t>(cp));
    auto const key = parseKey(utf8);
    REQUIRE(key.has_value());
    CHECK(key->codepoint == cp);
    CHECK(key->key == keyCodeFromCodepoint(cp));
    CHECK(key->key != KeyCode::Enter);
    CHECK(key->key != KeyCode::Tab);
    CHECK(key->key != KeyCode::Backspace);
    CHECK(key->key != KeyCode::Delete);
    CHECK(isTextProducingKey(key->key));
}

TEST_CASE("VtParser.Utf8.a_typed_tab_is_still_the_tab_key", "[tui,vtparser]")
{
    auto const key = parseKey("\t");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Tab);
    CHECK(key->codepoint == 0);
}

TEST_CASE("VtParser.Utf8.what_is_not_a_scalar_value_is_dropped", "[tui,vtparser]")
{
    // Each of these decodes, by arithmetic alone, to something no UTF-8 decoder may produce: an
    // encoded surrogate (the CESU-8 halves of U+1F600, as the Windows console input used to
    // deliver them), an overlong encoding at each width, and a value above U+10FFFF.
    auto const invalid = GENERATE(std::string_view { "\xED\xA0\xBD" },
                                  std::string_view { "\xED\xB8\x80" },
                                  std::string_view { "\xC0\xAF" },
                                  std::string_view { "\xE0\x80\xAF" },
                                  std::string_view { "\xF0\x80\x80\xAF" },
                                  std::string_view { "\xF4\x90\x80\x80" });
    CAPTURE(invalid);
    auto parser = VtParser {};
    CHECK(parser.feed(invalid).empty());

    // And the parser is back in the ground state: the next byte is itself.
    auto const next = parser.feed("a");
    REQUIRE(next.size() == 1);
    auto const* key = std::get_if<KeyEvent>(next.data());
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U'a');
}

// ============================================================================
// SGR mouse reports (DEC 1006), as every tracking mode delivers them
// ============================================================================

namespace
{

/// @brief Parses a VT sequence and returns every MouseEvent in it, in order.
auto parseMice(std::string_view seq) -> std::vector<MouseEvent>
{
    auto parser = VtParser {};
    auto mice = std::vector<MouseEvent> {};
    for (auto const& event: parser.feed(seq))
        if (auto const* mouse = std::get_if<MouseEvent>(&event))
            mice.push_back(*mouse);
    return mice;
}

} // namespace

TEST_CASE("VtParser.SGRMouse.motion_with_the_left_button_held_is_a_move_of_button_0", "[tui,vtparser]")
{
    // DEC 1002 and 1003 report motion with a button held as that button's code plus 32.
    auto const mice = parseMice("\033[<32;10;5M");
    REQUIRE(mice.size() == 1);
    CHECK(mice[0].type == MouseEvent::Type::Move);
    CHECK(mice[0].button == 0);
    CHECK(mice[0].x == 10);
    CHECK(mice[0].y == 5);
}

TEST_CASE("VtParser.SGRMouse.motion_with_no_button_held_is_a_move_of_button_3", "[tui,vtparser]")
{
    // Only DEC 1003 reports motion with no button held: code 3, "no button", plus 32.
    auto const mice = parseMice("\033[<35;11;6M");
    REQUIRE(mice.size() == 1);
    CHECK(mice[0].type == MouseEvent::Type::Move);
    CHECK(mice[0].button == 3);
    CHECK(mice[0].x == 11);
    CHECK(mice[0].y == 6);
}

TEST_CASE("VtParser.SGRMouse.motion_with_the_right_button_held_is_a_move_of_button_2", "[tui,vtparser]")
{
    auto const mice = parseMice("\033[<34;3;4M");
    REQUIRE(mice.size() == 1);
    CHECK(mice[0].type == MouseEvent::Type::Move);
    CHECK(mice[0].button == 2);
}

TEST_CASE("VtParser.SGRMouse.a_shift_drag_carries_the_modifier", "[tui,vtparser]")
{
    // 36 = 32 (motion) | 4 (Shift) | 0 (left button).
    auto const mice = parseMice("\033[<36;7;8M");
    REQUIRE(mice.size() == 1);
    CHECK(mice[0].type == MouseEvent::Type::Move);
    CHECK(mice[0].button == 0);
    CHECK(mice[0].modifiers == Modifier::Shift);
}

TEST_CASE("VtParser.SGRMouse.a_drag_is_a_press_moves_and_a_release", "[tui,vtparser]")
{
    auto const mice = parseMice("\033[<0;2;3M\033[<32;4;3M\033[<0;4;3m");
    REQUIRE(mice.size() == 3);
    CHECK(mice[0].type == MouseEvent::Type::Press);
    CHECK(mice[0].x == 2);
    CHECK(mice[1].type == MouseEvent::Type::Move);
    CHECK(mice[1].x == 4);
    CHECK(mice[2].type == MouseEvent::Type::Release);
    CHECK(mice[2].button == 0);
    CHECK(mice[2].x == 4);
    CHECK(mice[2].y == 3);
}

// ---------------------------------------------------------------------------
// OSC replies (opt-in: VtParser::OscRecognition::Response)
// ---------------------------------------------------------------------------

namespace
{
auto oscParser() -> VtParser
{
    return VtParser { VtParser::Options { .osc = VtParser::OscRecognition::Response } };
}
} // namespace

TEST_CASE("VtParser.OSC.reply_ended_by_ST", "[tui,vtparser]")
{
    auto parser = oscParser();
    auto const events = parser.feed("\033]5522;type=write:status=DONE\033\\");
    REQUIRE(events.size() == 1);
    auto const* osc = std::get_if<OscResponse>(events.data());
    REQUIRE(osc != nullptr);
    CHECK(osc->payload == "5522;type=write:status=DONE");
}

TEST_CASE("VtParser.OSC.reply_ended_by_BEL", "[tui,vtparser]")
{
    auto parser = oscParser();
    auto const events = parser.feed("\033]52;c;aGk=\a");
    REQUIRE(events.size() == 1);
    auto const* osc = std::get_if<OscResponse>(events.data());
    REQUIRE(osc != nullptr);
    CHECK(osc->payload == "52;c;aGk=");
}

TEST_CASE("VtParser.OSC.reply_split_across_feeds", "[tui,vtparser]")
{
    auto parser = oscParser();
    CHECK(parser.feed("\033]5522;ty").empty());
    CHECK(parser.feed("pe=write:status=EPERM\033").empty());
    auto const events = parser.feed("\\");
    REQUIRE(events.size() == 1);
    auto const* osc = std::get_if<OscResponse>(events.data());
    REQUIRE(osc != nullptr);
    CHECK(osc->payload == "5522;type=write:status=EPERM");
}

TEST_CASE("VtParser.OSC.overlong_reply_is_abandoned", "[tui,vtparser]")
{
    auto parser = oscParser();
    auto const events = parser.feed("\033]" + std::string(VtParser::MaxOscLength + 10, 'a'));
    CHECK(std::ranges::none_of(events, [](auto const& e) { return std::holds_alternative<OscResponse>(e); }));

    // Back in Ground: the next byte is a key again.
    auto const after = parser.feed("x");
    REQUIRE(after.size() == 1);
    auto const* key = std::get_if<KeyEvent>(after.data());
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U'x');
}

TEST_CASE("VtParser.OSC.default_parser_reads_ESC_bracket_as_Alt_bracket", "[tui,vtparser]")
{
    auto parser = VtParser {};
    auto const events = parser.feed("\033]");
    REQUIRE(events.size() == 1);
    auto const* key = std::get_if<KeyEvent>(events.data());
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U']');
    CHECK(key->modifiers == Modifier::Alt);
}

TEST_CASE("VtParser.OSC.response_is_a_protocol_report", "[tui,vtparser]")
{
    CHECK(isProtocolReport(InputEvent { OscResponse { .payload = "52;c;" } }));
}

// ============================================================================
// Legacy Shift+Tab (CSI Z)
// ============================================================================

TEST_CASE("VtParser.CSI.Z_is_shift_tab", "[tui,vtparser]")
{
    // ESC [ Z is what xterm and most terminals send for Shift+Tab when the Kitty keyboard protocol is
    // not in effect (core-cpp#63): one event, the same one the Kitty form CSI 9 ; 2 u yields.
    auto parser = VtParser {};
    auto const events = parser.feed("\033[Z");
    REQUIRE(events.size() == 1);
    auto const* key = std::get_if<KeyEvent>(&events.front());
    REQUIRE(key != nullptr);
    CHECK(key->key == KeyCode::Tab);
    CHECK(key->modifiers == Modifier::Shift);

    auto const kitty = parseKey("\033[9;2u");
    REQUIRE(kitty.has_value());
    CHECK(kitty->key == key->key);
    CHECK(kitty->modifiers == key->modifiers);
}

TEST_CASE("VtParser.CSI.Z_keeps_the_modifiers_it_carries", "[tui,vtparser]")
{
    // CSI 1 ; 5 Z: Shift+Tab with Ctrl held, in the xterm modifier encoding the arrow keys use.
    auto const key = parseKey("\033[1;5Z");
    REQUIRE(key.has_value());
    CHECK(key->key == KeyCode::Tab);
    CHECK(key->modifiers == (Modifier::Shift | Modifier::Ctrl));
}

// ============================================================================
// CSI dispatch: every final byte the parser answers, and what it ignores (core-cpp#22)
// ============================================================================

namespace
{

/// @brief Parses a VT sequence with a fresh parser and returns every event it yields.
auto parseAll(std::string_view seq) -> std::vector<InputEvent>
{
    auto parser = VtParser {};
    return parser.feed(seq);
}

/// @brief Parses a VT sequence that must yield exactly one event of type @p T, and returns it.
template <typename T>
auto parseOne(std::string_view seq) -> T
{
    auto const events = parseAll(seq);
    REQUIRE(events.size() == 1);
    auto const* event = std::get_if<T>(events.data());
    REQUIRE(event != nullptr);
    return *event;
}

} // namespace

TEST_CASE("VtParser.CSI.cursor_position_report", "[tui,vtparser]")
{
    auto const report = parseOne<CursorPositionReport>("\033[12;34R");
    CHECK(report.row == 12);
    CHECK(report.column == 34);

    // One parameter is not a report, and not a key either.
    CHECK(parseAll("\033[5R").empty());
}

TEST_CASE("VtParser.CSI.cell_size_report", "[tui,vtparser]")
{
    auto const report = parseOne<CellSizeReport>("\033[6;20;10t");
    CHECK(report.height == 20);
    CHECK(report.width == 10);

    // A window-size report (CSI 4 ; h ; w t) is not a cell size.
    CHECK(parseAll("\033[4;600;800t").empty());
}

TEST_CASE("VtParser.CSI.color_scheme_report", "[tui,vtparser]")
{
    CHECK(parseOne<ColorSchemeReport>("\033[?997;1n").mode == 1);
    CHECK(parseOne<ColorSchemeReport>("\033[?997;2n").mode == 2);
    CHECK(parseAll("\033[?996;1n").empty());
    CHECK(parseAll("\033[?997n").empty());
}

TEST_CASE("VtParser.CSI.device_attributes_report", "[tui,vtparser]")
{
    CHECK(parseOne<DeviceAttributesReport>("\033[?62;4;22c").attributes == std::vector { 62, 4, 22 });
    // Without the private marker it is a DA request's echo, not a report.
    CHECK(parseAll("\033[0c").empty());
}

TEST_CASE("VtParser.CSI.DECRQM_with_too_few_parameters_is_dropped", "[tui,vtparser]")
{
    CHECK(parseAll("\033[?2026$y").empty());
    CHECK(parseAll("\033[2026;1$y").empty());
}

TEST_CASE("VtParser.CSI.legacy_keys", "[tui,vtparser]")
{
    auto const [seq, expectedKey, expectedModifiers] = GENERATE(table<std::string_view, KeyCode, Modifier>({
        { "\033[A", KeyCode::Up, Modifier::None },
        { "\033[B", KeyCode::Down, Modifier::None },
        { "\033[C", KeyCode::Right, Modifier::None },
        { "\033[1;5D", KeyCode::Left, Modifier::Ctrl },
        { "\033[H", KeyCode::Home, Modifier::None },
        { "\033[1;3F", KeyCode::End, Modifier::Alt },
        { "\033[1~", KeyCode::Home, Modifier::None },
        { "\033[2~", KeyCode::Insert, Modifier::None },
        { "\033[3;2~", KeyCode::Delete, Modifier::Shift },
        { "\033[4~", KeyCode::End, Modifier::None },
        { "\033[5~", KeyCode::PageUp, Modifier::None },
        { "\033[6~", KeyCode::PageDown, Modifier::None },
        { "\033[11~", KeyCode::F1, Modifier::None },
        { "\033[15~", KeyCode::F5, Modifier::None },
        { "\033[24;5~", KeyCode::F12, Modifier::Ctrl },
        // '<' is not one of the private markers that suppress a key: this is CSI A with Shift.
        { "\033[<1;2A", KeyCode::Up, Modifier::Shift },
    }));
    CAPTURE(seq);
    auto const key = parseOne<KeyEvent>(seq);
    CHECK(key.key == expectedKey);
    CHECK(key.modifiers == expectedModifiers);
}

TEST_CASE("VtParser.CSI.sequences_without_a_meaning_are_dropped", "[tui,vtparser]")
{
    auto const seq = GENERATE(std::string_view { "\033[>1A" },
                              std::string_view { "\033[?1;2A" },
                              std::string_view { "\033[5X" },
                              std::string_view { "\033[~" },
                              std::string_view { "\033[99~" },
                              std::string_view { "\033[?200~" },
                              std::string_view { "\033[1I" },
                              std::string_view { "\033[1O" },
                              std::string_view { "\033[1;2M" },
                              std::string_view { "\033[<0;1M" });
    CAPTURE(seq);
    auto parser = VtParser {};
    CHECK(parser.feed(seq).empty());

    // And the parser is back in Ground.
    auto const next = parser.feed("a");
    REQUIRE(next.size() == 1);
    auto const* key = std::get_if<KeyEvent>(next.data());
    REQUIRE(key != nullptr);
    CHECK(key->codepoint == U'a');
}

TEST_CASE("VtParser.SGRMouse.wheel_buttons_release_modifiers_and_ui_handled", "[tui,vtparser]")
{
    auto const up = parseOne<MouseEvent>("\033[<64;5;6M");
    CHECK(up.type == MouseEvent::Type::ScrollUp);
    CHECK(up.button == 0);
    CHECK(up.x == 5);
    CHECK(up.y == 6);
    CHECK(up.modifiers == Modifier::None);
    CHECK_FALSE(up.uiHandled);

    auto const down = parseOne<MouseEvent>("\033[<65;1;2M");
    CHECK(down.type == MouseEvent::Type::ScrollDown);
    // The wheel reports no button: 65's low bits (1) are the direction, not a button number.
    CHECK(down.button == 0);

    // 80 = 64 (wheel up) | 16 (Ctrl).
    auto const ctrlWheel = parseOne<MouseEvent>("\033[<80;1;1M");
    CHECK(ctrlWheel.type == MouseEvent::Type::ScrollUp);
    CHECK(ctrlWheel.modifiers == Modifier::Ctrl);

    // 8 = Alt on a left press.
    auto const altPress = parseOne<MouseEvent>("\033[<8;1;1M");
    CHECK(altPress.type == MouseEvent::Type::Press);
    CHECK(altPress.button == 0);
    CHECK(altPress.modifiers == Modifier::Alt);

    auto const release = parseOne<MouseEvent>("\033[<2;3;4m");
    CHECK(release.type == MouseEvent::Type::Release);
    CHECK(release.button == 2);
    CHECK(release.x == 3);
    CHECK(release.y == 4);

    // The fourth parameter is passive mouse tracking's uiHandled flag (DEC 2029).
    CHECK(parseOne<MouseEvent>("\033[<0;1;1;1M").uiHandled);
    CHECK_FALSE(parseOne<MouseEvent>("\033[<0;1;1;0M").uiHandled);
}

TEST_CASE("VtParser.CSIu.functional_keys_in_the_private_use_area", "[tui,vtparser]")
{
    auto const [seq, expectedKey] = GENERATE(table<std::string_view, KeyCode>({
        { "\033[9u", KeyCode::Tab },
        { "\033[127u", KeyCode::Backspace },
        { "\033[13u", KeyCode::Enter },
        { "\033[57358u", KeyCode::CapsLock },
        { "\033[57359u", KeyCode::ScrollLock },
        { "\033[57363u", KeyCode::Menu },
        { "\033[57376u", KeyCode::F13 },
        { "\033[57398u", KeyCode::F35 },
        { "\033[57399u", KeyCode::Kp0 },
        { "\033[57427u", KeyCode::KpBegin },
        { "\033[57428u", KeyCode::MediaPlay },
        { "\033[57440u", KeyCode::MuteVolume },
        { "\033[57441u", KeyCode::LeftShift },
        { "\033[57452u", KeyCode::RightMeta },
        { "\033[57454u", KeyCode::IsoLevel5Shift },
    }));
    CAPTURE(seq);
    auto const key = parseOne<KeyEvent>(seq);
    CHECK(key.key == expectedKey);
    CHECK(key.codepoint == 0);
}

TEST_CASE("VtParser.CSIu.codes_without_a_key_are_dropped", "[tui,vtparser]")
{
    // A gap inside Kitty's functional range, the rest of the PUA, a surrogate, a code past U+10FFFF
    // (where KeyCode numbers its special keys: CSI 1114112 u must not be Enter), a control.
    auto const seq = GENERATE(std::string_view { "\033[57364u" },
                              std::string_view { "\033[57375u" },
                              std::string_view { "\033[57344u" },
                              std::string_view { "\033[57500u" },
                              std::string_view { "\033[63743u" },
                              std::string_view { "\033[55357u" },
                              std::string_view { "\033[1114112u" },
                              std::string_view { "\033[1179648u" },
                              std::string_view { "\033[1u" });
    CAPTURE(seq);
    CHECK(parseAll(seq).empty());
}

TEST_CASE("VtParser.CSIu.the_first_codepoint_past_the_PUA_is_printable", "[tui,vtparser]")
{
    auto const key = parseOne<KeyEvent>("\033[63744u");
    CHECK(key.codepoint == U'豈');
}

TEST_CASE("VtParser.CSIu.a_codepoint_past_the_BMP_is_text_not_a_special_key", "[tui,vtparser]")
{
    // Kitty reports a text key by its code point, which may lie past the BMP. U+10000 and U+10001
    // used to be KeyCode::Enter and KeyCode::Tab (core-cpp#69).
    // U+F0000 is supplementary private use: only the BMP's private-use area is Kitty's.
    auto const cp =
        GENERATE(char32_t { 0x10000 }, char32_t { 0x10001 }, char32_t { 0x1F600 }, char32_t { 0xF0000 });
    CAPTURE(static_cast<std::uint32_t>(cp));
    auto const key = parseOne<KeyEvent>(std::format("\033[{}u", static_cast<std::uint32_t>(cp)));
    CHECK(key.codepoint == cp);
    CHECK(key.key == keyCodeFromCodepoint(cp));
    CHECK(key.key != KeyCode::Enter);
    CHECK(key.key != KeyCode::Tab);
}

TEST_CASE("VtParser.CSIu.a_shifted_key_that_is_not_a_character_is_ignored", "[tui,vtparser]")
{
    // CSI 97:1114112;2u: a shifted-key field past U+10FFFF, where KeyCode numbers Enter. It is no
    // character, so it does not replace the key: the event stays Shift+a, never Enter.
    auto const key = parseOne<KeyEvent>("\033[97:1114112;2u");
    CHECK(key.key == keyCodeFromCodepoint(U'a'));
    CHECK(key.codepoint == U'a');
    CHECK(key.modifiers == Modifier::Shift);
}

TEST_CASE("VtParser.Win32Input.a_reported_character_past_U10FFFF_is_not_a_key", "[tui,vtparser]")
{
    // VK 'A' with a bogus reported character of 1114112, KeyCode::Enter's value: the letter types
    // itself instead; a key with no letter of its own types nothing.
    auto const key = parseOne<KeyEvent>("\033[65;30;1114112;1;0;1_");
    CHECK(key.key == keyCodeFromCodepoint(U'a'));
    CHECK(key.codepoint == U'a');
    CHECK(parseAll("\033[186;0;1114112;1;0;1_").empty());
}

TEST_CASE("VtParser.Win32Input.a_key_without_a_character_is_dropped", "[tui,vtparser]")
{
    // VK_OEM_1 with no character, and a lone low surrogate.
    CHECK(parseAll("\033[186;0;0;1;0;1_").empty());
    CHECK(parseAll("\033[0;0;56832;1;0;1_").empty());
    CHECK(parseAll("\033[_").empty());
}

TEST_CASE("VtParser.Win32Input.altgr_letter_is_the_composed_character", "[tui,vtparser]")
{
    // AltGr+E on a German layout: VK 'E', U+20AC, RightAlt|LeftCtrl.
    auto const key = parseOne<KeyEvent>("\033[69;18;8364;1;9;1_");
    CHECK(key.codepoint == U'€');
    CHECK(key.modifiers == Modifier::None);
}

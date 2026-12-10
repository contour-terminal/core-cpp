// SPDX-License-Identifier: Apache-2.0
#include <core/tui/CompletionPopup.hpp>
#include <core/tui/TestHelpers.hpp>
#include <core/tui/completer/Completer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

using namespace core::tui;
using namespace core::tui::completer;
using namespace core::tui::test;

// ============================================================================
// Visibility and item management tests
// ============================================================================

TEST_CASE("CompletionPopup.initial_state")
{
    CompletionPopup const popup;

    CHECK_FALSE(popup.visible());
    CHECK(popup.empty());
    CHECK(popup.itemCount() == 0);
    CHECK(popup.selectedItem() == nullptr);
}

TEST_CASE("CompletionPopup.show_with_items")
{
    CompletionPopup popup;

    auto items = makeItems({ "apple", "banana", "cherry" });
    popup.show(std::move(items));

    CHECK(popup.visible());
    CHECK(popup.itemCount() == 3);
    CHECK(popup.selectedIndex() == 0);
    REQUIRE(popup.selectedItem() != nullptr);
    CHECK(popup.selectedItem()->text == "apple");
}

TEST_CASE("CompletionPopup.show_with_empty_items")
{
    CompletionPopup popup;

    popup.show({});

    CHECK_FALSE(popup.visible());
    CHECK(popup.empty());
}

TEST_CASE("CompletionPopup.hide")
{
    CompletionPopup popup;

    popup.show(makeItems({ "test" }));
    CHECK(popup.visible());

    popup.hide();
    CHECK_FALSE(popup.visible());
    CHECK(popup.empty());
    CHECK(popup.selectedItem() == nullptr);
}

// ============================================================================
// Selection navigation tests
// ============================================================================

TEST_CASE("CompletionPopup.selectNext")
{
    CompletionPopup popup;
    popup.show(makeItems({ "a", "b", "c" }));

    CHECK(popup.selectedIndex() == 0);

    popup.selectNext();
    CHECK(popup.selectedIndex() == 1);

    popup.selectNext();
    CHECK(popup.selectedIndex() == 2);

    // Wrap around
    popup.selectNext();
    CHECK(popup.selectedIndex() == 0);
}

TEST_CASE("CompletionPopup.selectPrev")
{
    CompletionPopup popup;
    popup.show(makeItems({ "a", "b", "c" }));

    CHECK(popup.selectedIndex() == 0);

    // Wrap around to last
    popup.selectPrev();
    CHECK(popup.selectedIndex() == 2);

    popup.selectPrev();
    CHECK(popup.selectedIndex() == 1);
}

TEST_CASE("CompletionPopup.selectFirst_and_selectLast")
{
    CompletionPopup popup;
    popup.show(makeItems({ "a", "b", "c", "d", "e" }));

    popup.selectLast();
    CHECK(popup.selectedIndex() == 4);

    popup.selectFirst();
    CHECK(popup.selectedIndex() == 0);
}

TEST_CASE("CompletionPopup.pageDown_and_pageUp")
{
    CompletionPopup popup;
    popup.setMaxVisible(3);
    popup.show(makeItems({ "a", "b", "c", "d", "e", "f", "g", "h" }));

    popup.pageDown();
    CHECK(popup.selectedIndex() == 3);

    popup.pageDown();
    CHECK(popup.selectedIndex() == 6);

    popup.pageDown();
    CHECK(popup.selectedIndex() == 7); // Last item

    popup.pageUp();
    CHECK(popup.selectedIndex() == 4);

    popup.pageUp();
    CHECK(popup.selectedIndex() == 1);

    popup.pageUp();
    CHECK(popup.selectedIndex() == 0); // First item
}

// ============================================================================
// Keyboard event handling tests
// ============================================================================

TEST_CASE("CompletionPopup.keyboard_navigation_down")
{
    CompletionPopup popup;
    popup.show(makeItems({ "a", "b", "c" }));

    auto action = popup.processEvent(specialKey(KeyCode::Down));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 1);
}

TEST_CASE("CompletionPopup.keyboard_navigation_up")
{
    CompletionPopup popup;
    popup.show(makeItems({ "a", "b", "c" }));
    popup.selectNext(); // Go to index 1

    auto action = popup.processEvent(specialKey(KeyCode::Up));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 0);
}

TEST_CASE("CompletionPopup.keyboard_navigation_ctrl_j_k")
{
    CompletionPopup popup;
    popup.show(makeItems({ "a", "b", "c" }));

    // Ctrl+J = Down
    auto action = popup.processEvent(charKey('j', Modifier::Ctrl));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 1);

    // Ctrl+K = Up
    action = popup.processEvent(charKey('k', Modifier::Ctrl));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 0);
}

TEST_CASE("CompletionPopup.accept_with_enter")
{
    CompletionPopup popup;
    popup.show(makeItems({ "test" }));

    auto action = popup.processEvent(specialKey(KeyCode::Enter));
    CHECK(action == CompletionAction::Accepted);
}

TEST_CASE("CompletionPopup.tab_cycles_next")
{
    CompletionPopup popup;
    popup.show(makeItems({ "apple", "banana", "cherry" }));

    CHECK(popup.selectedIndex() == 0);

    auto action = popup.processEvent(specialKey(KeyCode::Tab));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 1);

    action = popup.processEvent(specialKey(KeyCode::Tab));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 2);

    // Wrap around
    action = popup.processEvent(specialKey(KeyCode::Tab));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 0);
}

TEST_CASE("CompletionPopup.shift_tab_cycles_prev")
{
    CompletionPopup popup;
    popup.show(makeItems({ "apple", "banana", "cherry" }));

    CHECK(popup.selectedIndex() == 0);

    // Wrap around to last
    auto action = popup.processEvent(specialKey(KeyCode::Tab, Modifier::Shift));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 2);

    action = popup.processEvent(specialKey(KeyCode::Tab, Modifier::Shift));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 1);

    action = popup.processEvent(specialKey(KeyCode::Tab, Modifier::Shift));
    CHECK(action == CompletionAction::Changed);
    CHECK(popup.selectedIndex() == 0);
}

TEST_CASE("CompletionPopup.dismiss_with_escape")
{
    CompletionPopup popup;
    popup.show(makeItems({ "test" }));

    auto action = popup.processEvent(specialKey(KeyCode::Escape));
    CHECK(action == CompletionAction::Dismissed);
}

TEST_CASE("CompletionPopup.unhandled_key_dismisses")
{
    CompletionPopup popup;
    popup.show(makeItems({ "test" }));

    // A regular character key should dismiss
    auto action = popup.processEvent(charKey('x'));
    CHECK(action == CompletionAction::Dismissed);
}

TEST_CASE("CompletionPopup.events_when_hidden")
{
    CompletionPopup popup;
    // Don't show it

    auto action = popup.processEvent(specialKey(KeyCode::Down));
    CHECK(action == CompletionAction::Dismissed);
}

// ============================================================================
// Configuration tests
// ============================================================================

TEST_CASE("CompletionPopup.maxVisible")
{
    CompletionPopup popup;

    popup.setMaxVisible(5);
    CHECK(popup.maxVisible() == 5);

    popup.setMaxVisible(0); // Should be clamped to 1
    CHECK(popup.maxVisible() == 1);
}

TEST_CASE("CompletionPopup.itemAt")
{
    CompletionPopup popup;
    popup.show(makeItems({ "a", "b", "c" }));

    REQUIRE(popup.itemAt(0) != nullptr);
    CHECK(popup.itemAt(0)->text == "a");

    REQUIRE(popup.itemAt(1) != nullptr);
    CHECK(popup.itemAt(1)->text == "b");

    REQUIRE(popup.itemAt(2) != nullptr);
    CHECK(popup.itemAt(2)->text == "c");

    CHECK(popup.itemAt(3) == nullptr); // Out of bounds
}

// ============================================================================
// Rendering tests
// ============================================================================

TEST_CASE("CompletionPopup.preferredSize")
{
    CompletionPopup popup;

    // Empty popup has no size
    auto size = popup.preferredSize();
    CHECK(size.width == 0);
    CHECK(size.height == 0);

    // With items
    popup.show(makeItems({ "apple", "banana" }));
    size = popup.preferredSize();
    CHECK(size.width > 0);
    CHECK(size.height > 0);
}

TEST_CASE("CompletionPopup.render_contains_items")
{
    CompletionPopup popup;
    popup.show(makeItems({ "apple", "banana" }));

    auto rendered = renderPopup(popup, 30, 10);

    // Should contain the item text
    CHECK(rendered.contains("apple"));
    CHECK(rendered.contains("banana"));
}

TEST_CASE("CompletionPopup.render_with_descriptions")
{
    CompletionPopup popup;
    popup.show(makeItemsWithDesc({ { "git", "version control" }, { "grep", "search tool" } }));

    auto rendered = renderPopup(popup, 40, 10);

    CHECK(rendered.contains("git"));
    CHECK(rendered.contains("grep"));
    // Descriptions may or may not be visible depending on width
}

TEST_CASE("CompletionPopup.renderedHeight_and_renderedWidth")
{
    CompletionPopup popup;
    popup.show(makeItems({ "a", "b", "c" }));

    // Render to get dimensions
    Buffer buffer(10, 30);
    buffer.clear();
    Theme const theme;
    Canvas canvas(buffer, Rect { .x = 0, .y = 0, .width = 30, .height = 10 }, theme);
    popup.render(canvas);

    CHECK(popup.renderedHeight() > 0);
    CHECK(popup.renderedWidth() > 0);
}

// ============================================================================
// updateItems() tests
// ============================================================================

TEST_CASE("CompletionPopup.updateItems_preserves_selection")
{
    CompletionPopup popup;
    popup.show(makeItems({ "apple", "banana", "cherry" }));

    popup.selectNext(); // Select "banana"
    REQUIRE(popup.selectedItem() != nullptr);
    CHECK(popup.selectedItem()->text == "banana");

    // Update with list still containing "banana"
    popup.updateItems(makeItems({ "banana", "cherry" }));

    CHECK(popup.visible());
    REQUIRE(popup.selectedItem() != nullptr);
    CHECK(popup.selectedItem()->text == "banana"); // Still selected
}

TEST_CASE("CompletionPopup.updateItems_selects_first_when_not_found")
{
    CompletionPopup popup;
    popup.show(makeItems({ "apple", "banana", "cherry" }));

    popup.selectNext(); // Select "banana"
    REQUIRE(popup.selectedItem() != nullptr);
    CHECK(popup.selectedItem()->text == "banana");

    // Update with list NOT containing "banana"
    popup.updateItems(makeItems({ "cherry", "date" }));

    CHECK(popup.visible());
    REQUIRE(popup.selectedItem() != nullptr);
    CHECK(popup.selectedItem()->text == "cherry"); // First item selected
}

TEST_CASE("CompletionPopup.updateItems_hides_on_empty")
{
    CompletionPopup popup;
    popup.show(makeItems({ "apple", "banana" }));
    CHECK(popup.visible());

    popup.updateItems({});

    CHECK_FALSE(popup.visible());
}

TEST_CASE("CompletionPopup.updateItems_from_hidden_state")
{
    CompletionPopup popup;
    CHECK_FALSE(popup.visible());

    // Update with items when not visible
    popup.updateItems(makeItems({ "apple", "banana" }));

    CHECK(popup.visible());
    CHECK(popup.itemCount() == 2);
    REQUIRE(popup.selectedItem() != nullptr);
    CHECK(popup.selectedItem()->text == "apple"); // First item selected
}

// ============================================================================
// items() accessor tests
// ============================================================================

TEST_CASE("CompletionPopup.items_accessor_empty")
{
    CompletionPopup const popup;

    auto const& items = popup.items();
    CHECK(items.empty());
}

TEST_CASE("CompletionPopup.items_accessor_with_items")
{
    CompletionPopup popup;
    popup.show(makeItems({ "foo", "foobar", "food" }));

    auto const& items = popup.items();
    REQUIRE(items.size() == 3);
    CHECK(items[0].text == "foo");
    CHECK(items[1].text == "foobar");
    CHECK(items[2].text == "food");
}

TEST_CASE("CompletionPopup.items_lcp_integration")
{
    CompletionPopup popup;
    popup.show(makeItems({ "foobar", "food", "football" }));

    // Verify findCommonPrefix works with items from popup
    auto const prefix = Completer::findCommonPrefix(popup.items());
    CHECK(prefix == "foo");
}

TEST_CASE("CompletionPopup.items_lcp_no_common_prefix")
{
    CompletionPopup popup;
    popup.show(makeItems({ "apple", "banana", "cherry" }));

    auto const prefix = Completer::findCommonPrefix(popup.items());
    CHECK(prefix.empty());
}

TEST_CASE("CompletionPopup.items_lcp_full_match")
{
    CompletionPopup popup;
    popup.show(makeItems({ "hello", "hello" }));

    auto const prefix = Completer::findCommonPrefix(popup.items());
    CHECK(prefix == "hello");
}

// ============================================================================
// Detail panel tests
// ============================================================================

TEST_CASE("CompletionPopup.detail_panel_preferred_size_includes_detail_width")
{
    CompletionPopup popup;

    // Without detail
    popup.show(makeItems({ "apple", "banana" }));
    auto sizeWithout = popup.preferredSize();

    // With detail
    popup.show(makeItemsWithDetail({
        { "apple", "fruit", "**apple** : `fruit`\n\nA delicious red fruit." },
        { "banana", "fruit", "**banana** : `fruit`\n\nA yellow tropical fruit." },
    }));
    auto sizeWith = popup.preferredSize();

    // Size with detail should be wider
    CHECK(sizeWith.width > sizeWithout.width);
    // Height should be the same
    CHECK(sizeWith.height == sizeWithout.height);
}

TEST_CASE("CompletionPopup.detail_panel_not_shown_when_detail_empty")
{
    CompletionPopup popup;
    popup.show(makeItems({ "apple", "banana" }));

    auto size = popup.preferredSize();

    // Render and check width matches menu only (no detail panel)
    Buffer buffer(10, 60);
    buffer.clear();
    Theme const theme;
    Canvas canvas(buffer, Rect { .x = 0, .y = 0, .width = 60, .height = 10 }, theme);
    popup.render(canvas);

    // renderedWidth should match the menu width (no extra detail panel)
    CHECK(popup.renderedWidth() == size.width);
}

TEST_CASE("CompletionPopup.detail_content_updates_on_selection_change")
{
    CompletionPopup popup;
    popup.show(makeItemsWithDetail({
        { "alpha", "desc1", "**alpha** detail" },
        { "beta", "desc2", "**beta** detail" },
        { "gamma", "desc3", "" }, // No detail
    }));

    // Initial selection should have detail
    auto size1 = popup.preferredSize();
    CHECK(size1.width > 0);

    // Select item with no detail
    popup.selectNext(); // beta
    popup.selectNext(); // gamma (no detail)

    static_cast<void>(popup.preferredSize());

    // After selecting item with no detail, width should shrink
    // (the detail panel is not shown)
    // Re-select an item with detail to confirm it comes back
    popup.selectFirst(); // alpha
    auto sizeBack = popup.preferredSize();
    CHECK(sizeBack.width == size1.width);
}

// ============================================================================
// render() characterization: the text and the style of every cell
// ============================================================================

namespace
{

/// Whether two styles are the same in every attribute.
bool sameStyle(Style const& a, Style const& b)
{
    return a.fg == b.fg && a.bg == b.bg && a.bold == b.bold && a.italic == b.italic
           && a.underline == b.underline && a.strikethrough == b.strikethrough && a.dim == b.dim
           && a.inverse == b.inverse && a.underlineStyle == b.underlineStyle
           && a.underlineColor == b.underlineColor;
}

/// Renders @p popup into a @p width x @p height buffer and returns its text, a separator line, and one
/// letter per cell naming the theme style the cell carries: s selected, m match, d description,
/// i item, b border, u muted, D detail, . unstyled, ? anything else (the first that matches wins).
std::string renderFrame(CompletionPopup& popup, int width, int height)
{
    Buffer buffer(height, width);
    buffer.clear();
    auto theme = Theme {};
    auto const paint = [](Style& style, std::uint8_t color) {
        style.fg = color;
    };
    paint(theme.completionSelected, 1);
    paint(theme.completionMatch, 2);
    paint(theme.completionDesc, 3);
    paint(theme.completionItem, 4);
    paint(theme.dialogBorder, 5);
    paint(theme.textMuted, 6);
    paint(theme.completionDetail, 7);
    Canvas canvas(buffer, Rect { .x = 0, .y = 0, .width = width, .height = height }, theme);
    popup.render(canvas);

    auto const legend = std::vector<std::pair<char, Style>> {
        { 's', theme.completionSelected }, { 'm', theme.completionMatch },
        { 'd', theme.completionDesc },     { 'i', theme.completionItem },
        { 'b', theme.dialogBorder },       { 'u', theme.textMuted },
        { 'D', theme.completionDetail },   { '.', Style {} },
    };
    auto result = canvasToString(buffer) + "\n--";
    for (auto const row: std::views::iota(0, height))
    {
        result += '\n';
        for (auto const col: std::views::iota(0, width))
        {
            auto const style = styleAt(buffer, row, col);
            auto const it =
                std::ranges::find_if(legend, [&](auto const& e) { return sameStyle(e.second, style); });
            result += it != legend.end() ? it->first : '?';
        }
    }
    result +=
        "\nsize " + std::to_string(popup.renderedWidth()) + 'x' + std::to_string(popup.renderedHeight());
    return result;
}

/// An item with a description and the grapheme positions a fuzzy match highlighted.
completer::CompletionItem matchedItem(std::string const& text,
                                      std::string description,
                                      std::vector<size_t> positions)
{
    return completer::CompletionItem { .text = text,
                                       .displayText = text,
                                       .description = std::move(description),
                                       .detail = {},
                                       .score = 0,
                                       .matchPositions = std::move(positions) };
}

} // namespace

TEST_CASE("CompletionPopup.render_golden_fitsWithHighlightsAndScrollIndicators")
{
    CompletionPopup popup;
    popup.setMaxVisible(2);
    popup.show({ matchedItem("alpha", "", { 0, 2 }),
                 matchedItem("beta", "letter", { 0, 3 }),
                 matchedItem("gamma", "", {}),
                 matchedItem("delta", "", {}) });
    popup.selectNext();
    popup.selectNext();

    CHECK(renderFrame(popup, 30, 5)
          == "┌─────────────▲┐              \n"
             "│beta    letter│              \n"
             "│gamma         │              \n"
             "└─────────────▼┘              \n"
             "                              \n"
             "--\n"
             "bbbbbbbbbbbbbbub..............\n"
             "bmiimiiiiddddddb..............\n"
             "bssssssssssssssb..............\n"
             "bbbbbbbbbbbbbbub..............\n"
             "..............................\n"
             "size 16x4");
}

TEST_CASE("CompletionPopup.render_golden_truncatesTextAndDescription")
{
    CompletionPopup popup;
    popup.show({ matchedItem("short", "a long description here", { 0 }),
                 matchedItem("twelvecharsx", "ninechars", { 1 }),
                 matchedItem("averyveryverylongname", "description text", { 0 }) });

    CHECK(renderFrame(popup, 24, 5)
          == "┌──────────────────────┐\n"
             "│short     a long desc…│\n"
             "│twelvech...  ninechars│\n"
             "│averyve...     descri…│\n"
             "└──────────────────────┘\n"
             "--\n"
             "bbbbbbbbbbbbbbbbbbbbbbbb\n"
             "bmsssssssssddddddddddddb\n"
             "biiiiiiiiiiiiidddddddddb\n"
             "biiiiiiiiiiiiiiidddddddb\n"
             "bbbbbbbbbbbbbbbbbbbbbbbb\n"
             "size 24x5");
}

TEST_CASE("CompletionPopup.render_golden_narrowDropsTheDescription")
{
    CompletionPopup popup;
    popup.show({ matchedItem("abcdefghijklmnopqrst", "0123456789", {}), matchedItem("ab", "", { 1 }) });

    CHECK(renderFrame(popup, 14, 4)
          == "┌────────────┐\n"
             "│abcdefghi...│\n"
             "│ab          │\n"
             "└────────────┘\n"
             "--\n"
             "bbbbbbbbbbbbbb\n"
             "bssssssssssssb\n"
             "bimiiiiiiiiiib\n"
             "bbbbbbbbbbbbbb\n"
             "size 14x4");
}

TEST_CASE("CompletionPopup.render_golden_narrowDescriptionNeedsSixColumns")
{
    // Both rows are too narrow for text and description; the text keeps its full width. "abcdefg"
    // leaves 5 columns, too few for any of the description; "abcdef" leaves 6, enough for an ellipsis.
    CompletionPopup popup;
    popup.show({ matchedItem("abcdefg", "0123456789", {}), matchedItem("abcdef", "0123456789", {}) });

    CHECK(renderFrame(popup, 14, 4)
          == "┌────────────┐\n"
             "│abcdefg     │\n"
             "│abcdef     …│\n"
             "└────────────┘\n"
             "--\n"
             "bbbbbbbbbbbbbb\n"
             "bssssssssssssb\n"
             "biiiiiiiiiiidb\n"
             "bbbbbbbbbbbbbb\n"
             "size 14x4");
}

TEST_CASE("CompletionPopup.render_golden_detailPanel")
{
    CompletionPopup popup;
    popup.show(makeItemsWithDetail({
        { "apple", "fruit", "**apple** : `fruit`\n\nA red fruit." },
        { "kiwi", "fruit", "" },
    }));

    CHECK(renderFrame(popup, 60, 4)
          == "┌──────────────┬───────────────────┐                        \n"
             "│apple    fruit│apple : fruit      │                        \n"
             "│kiwi     fruit│                   │                        \n"
             "└──────────────┴───────────────────┘                        \n"
             "--\n"
             "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb........................\n"
             "bsssssssssdddddb?????...?????DDDDD.b........................\n"
             "biiiiiiiiidddddbDDDDDDDDDDDDDDDDDD.b........................\n"
             "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb........................\n"
             "size 36x4");
}

TEST_CASE("CompletionPopup.render_golden_detailPanelNeedsRoom")
{
    CompletionPopup popup;
    popup.show(makeItemsWithDetail({ { "apple", "fruit", "**apple** detail" } }));

    CHECK(renderFrame(popup, 30, 3)
          == "┌──────────────┐              \n"
             "│apple    fruit│              \n"
             "└──────────────┘              \n"
             "--\n"
             "bbbbbbbbbbbbbbbb..............\n"
             "bsssssssssdddddb..............\n"
             "bbbbbbbbbbbbbbbb..............\n"
             "size 16x3");
}

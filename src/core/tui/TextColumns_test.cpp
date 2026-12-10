// SPDX-License-Identifier: Apache-2.0
// Text measured and cut in display columns at grapheme-cluster boundaries, never in bytes or code points
// (core-cpp#68): the helpers of Text.hpp, and the two drawing paths that used to cut by bytes.
#include <core/tui/Buffer.hpp>
#include <core/tui/Canvas.hpp>
#include <core/tui/List.hpp>
#include <core/tui/Rect.hpp>
#include <core/tui/TestHelpers.hpp>
#include <core/tui/Text.hpp>
#include <core/tui/Theme.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace core::tui;
using core::tui::test::canvasToString;

namespace
{

/// The first row of a box of @p width columns drawn with @p title, aligned by @p align.
auto boxTop(int width, std::string_view title, TitleAlign align) -> std::string
{
    auto buffer = Buffer(3, width);
    buffer.clear();
    auto const theme = Theme {};
    auto canvas = Canvas(buffer, Rect { .x = 0, .y = 0, .width = width, .height = 3 }, theme);
    canvas.drawBox(
        Rect { .x = 0, .y = 0, .width = width, .height = 3 }, BorderStyle::Single, Style {}, title, align);
    return canvasToString(buffer, Rect { .x = 0, .y = 0, .width = width, .height = 1 });
}

/// The one row a list of @p label draws in @p width columns.
auto listRow(std::string label, int width) -> std::string
{
    auto buffer = Buffer(1, width);
    buffer.clear();
    auto const theme = Theme {};
    auto canvas = Canvas(buffer, Rect { .x = 0, .y = 0, .width = width, .height = 1 }, theme);
    auto list = List(std::vector<ListItem> { ListItem { .label = std::move(label) } });
    list.render(canvas);
    return canvasToString(buffer);
}

} // namespace

TEST_CASE("Text.displayWidth counts display columns of grapheme clusters", "[tui][text]")
{
    CHECK(displayWidth("abc") == 3);
    CHECK(displayWidth("Ünïcode") == 7);
    CHECK(displayWidth("日本") == 4); // wide: two columns each
    CHECK(displayWidth("éx") == 2);   // a combining mark stays with its base
    CHECK(displayWidth("") == 0);
}

TEST_CASE("Text.cutToDisplayWidth keeps whole grapheme clusters that fit", "[tui][text]")
{
    CHECK(cutToDisplayWidth("日本語", 5) == "日本");
    CHECK(cutToDisplayWidth("日本語", 4) == "日本");
    CHECK(cutToDisplayWidth("Ünïcode", 3) == "Ünï");
    CHECK(cutToDisplayWidth("éx", 1) == "é");
    CHECK(cutToDisplayWidth("abc", 10) == "abc");
    CHECK(cutToDisplayWidth("日", 1).empty());
    CHECK(cutToDisplayWidth("abc", 0).empty());
}

TEST_CASE("Text.truncate cuts at a cluster and keeps the ellipsis inside the width", "[tui][text]")
{
    CHECK(core::tui::truncate("Ünïcode", 5) == "Ünïc…");
    CHECK(core::tui::truncate("日本語テキスト", 6) == "日本…");
    CHECK(core::tui::truncate("short", 10) == "short");
    CHECK(displayWidth(core::tui::truncate("日本語テキスト", 7)) <= 7);
}

TEST_CASE("Canvas.drawBox measures and cuts its title in display columns", "[tui][text]")
{
    // Three columns free between the corners' padding: three characters, whatever their bytes.
    CHECK(boxTop(7, "Ünïcode", TitleAlign::Left) == "┌─Ünï─┐");
    // Two columns free: "▾" is three bytes and one column, so the title is not dropped.
    CHECK(boxTop(6, "▾ Info", TitleAlign::Left) == "┌─▾ ─┐");
    // Centred by its four columns, not its six bytes.
    CHECK(boxTop(12, "日本", TitleAlign::Center) == "┌───日本───┐");
    CHECK(boxTop(12, "日本", TitleAlign::Right) == "┌─────日本─┐");
}

TEST_CASE("List.render shortens a label in display columns, never inside a character", "[tui][text]")
{
    // Six columns for the label after the two-column cursor: two wide characters and the ellipsis.
    CHECK(listRow("日本語テキスト", 8) == "▶ 日本… ");
    CHECK(listRow("Ünïcode labels", 8) == "▶ Ünïco…");
}

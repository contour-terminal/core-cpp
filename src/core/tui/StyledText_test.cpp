// SPDX-License-Identifier: Apache-2.0
#include <core/tui/GenericSyntaxHighlighter.hpp>
#include <core/tui/MarkdownRenderer.hpp>
#include <core/tui/StyledText.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace core::tui;

// ============================================================================
// StyledText table tests
// ============================================================================

TEST_CASE("StyledText.table.basic")
{
    auto const text = StyledText::fromMarkdown("| Name | Age |\n|------|-----|\n| Alice | 30 |\n");

    // Should have multiple lines (top border, header, separator, data, bottom border)
    CHECK(text.lineCount() >= 5);

    // Collect all text from all lines
    std::string allText;
    for (auto const& line: text.lines())
        for (auto const& span: line)
            allText += span.text;

    CHECK(allText.contains("Name"));
    CHECK(allText.contains("Age"));
    CHECK(allText.contains("Alice"));
    CHECK(allText.contains("30"));
}

TEST_CASE("StyledText.table.no_separator_not_rendered_as_table")
{
    auto const text = StyledText::fromMarkdown("| A | B |\n| C | D |\n");

    // Without a separator, this should be plain text (2 lines), not a table (5+ lines)
    CHECK(text.lineCount() <= 3); // 2 lines + possibly trailing empty
}

TEST_CASE("StyledText.table.border_style")
{
    auto theme = MarkdownRenderer::defaultTheme();
    auto const text = StyledText::fromMarkdown("| H |\n|---|\n| D |\n", 0, &theme);

    // Check that table border spans have the tableBorder style (dim)
    bool foundBorderSpan = false;
    for (auto const& line: text.lines())
    {
        for (auto const& span: line)
        {
            if (span.style.dim)
            {
                foundBorderSpan = true;
                break;
            }
        }
        if (foundBorderSpan)
            break;
    }
    CHECK(foundBorderSpan);
}

TEST_CASE("StyledText.table.header_bold")
{
    auto theme = MarkdownRenderer::defaultTheme();
    auto const text = StyledText::fromMarkdown("| Header |\n|--------|\n| Data |\n", 0, &theme);

    // Check that at least one span with header text is bold
    bool foundBoldHeader = false;
    for (auto const& line: text.lines())
    {
        for (auto const& span: line)
        {
            if (span.text.contains("Header") && span.style.bold)
            {
                foundBoldHeader = true;
                break;
            }
        }
        if (foundBoldHeader)
            break;
    }
    CHECK(foundBoldHeader);
}

TEST_CASE("StyledText.table.multiple_columns")
{
    auto const text =
        StyledText::fromMarkdown("| A | B | C |\n|---|---|---|\n| 1 | 2 | 3 |\n| 4 | 5 | 6 |\n");

    // Should have at least 6 lines: top border, header, separator, 2 data rows, bottom border
    CHECK(text.lineCount() >= 6);

    std::string allText;
    for (auto const& line: text.lines())
        for (auto const& span: line)
            allText += span.text;

    CHECK(allText.contains('1'));
    CHECK(allText.contains('6'));
}

TEST_CASE("StyledText.table.followed_by_paragraph")
{
    auto const text = StyledText::fromMarkdown("| H |\n|---|\n| D |\n\nAfter table.\n");

    std::string allText;
    for (auto const& line: text.lines())
        for (auto const& span: line)
            allText += span.text;

    CHECK(allText.contains('H'));
    CHECK(allText.contains('D'));
    CHECK(allText.contains("After table."));
}

TEST_CASE("StyledText.table.alignment_right")
{
    auto const text = StyledText::fromMarkdown("| Num |\n|----:|\n| 42 |\n");

    // Collect data row text
    std::string allText;
    for (auto const& line: text.lines())
        for (auto const& span: line)
            allText += span.text;

    // "42" should be present with leading spaces (right-aligned)
    CHECK(allText.contains("42"));
}

// ============================================================================
// Registered syntax highlighters
// ============================================================================

namespace
{
/// @brief A highlighter that marks the first character of a line and leaves the rest alone.
///
/// A highlighted code line then arrives as two spans where an unhighlighted one arrives whole,
/// which is what tells the two apart without asserting on colours.
auto firstCharacterHighlighter() -> HighlightFunction
{
    return [](std::string_view line, HighlightState state) {
        auto map = HighlightMap(line.size(), HighlightCategory::Default);
        if (!map.empty())
            map[0] = HighlightCategory::Keyword;
        return std::pair { std::move(map), state };
    };
}

/// @brief The text of every span of the line that holds @p needle, in order.
auto spansOfLineContaining(StyledText const& text, std::string_view needle) -> std::vector<std::string>
{
    for (auto const& line: text.lines())
    {
        auto whole = std::string {};
        for (auto const& span: line)
            whole += span.text;
        if (whole.contains(needle))
        {
            auto spans = std::vector<std::string> {};
            for (auto const& span: line)
                spans.push_back(span.text);
            return spans;
        }
    }
    return {};
}
} // namespace

TEST_CASE("StyledText.fromMarkdown.a_registered_fence_tag_highlights_its_code_block")
{
    // fromMarkdown() is the second line of the migration snippet a consumer pastes, so its
    // registry argument is the first one they exercise.
    auto registry = SyntaxHighlighterRegistry {};
    REQUIRE(registry
                .registerLanguage({ .name = "toy",
                                    .extensions = { ".toy" },
                                    .fenceTags = { "toy" },
                                    .highlight = firstCharacterHighlighter() })
                .has_value());

    auto const text = StyledText::fromMarkdown("```toy\nlet x\n```\n", 0, nullptr, &registry);

    CHECK(spansOfLineContaining(text, "let x") == std::vector<std::string> { "l", "et x" });
}

TEST_CASE("StyledText.fromMarkdown.an_unregistered_fence_tag_stays_plain_text")
{
    auto const registry = SyntaxHighlighterRegistry {};
    auto const text = StyledText::fromMarkdown("```toy\nlet x\n```\n", 0, nullptr, &registry);

    CHECK(spansOfLineContaining(text, "let x") == std::vector<std::string> { "let x" });
}

TEST_CASE("StyledText.fromMarkdown.without_a_registry_a_registered_fence_tag_is_plain_text")
{
    auto const text = StyledText::fromMarkdown("```toy\nlet x\n```\n");

    CHECK(spansOfLineContaining(text, "let x") == std::vector<std::string> { "let x" });
}

TEST_CASE("StyledText.fromMarkdown.a_builtin_fence_tag_still_highlights_beside_a_registered_one")
{
    auto registry = SyntaxHighlighterRegistry {};
    REQUIRE(registry
                .registerLanguage({ .name = "toy",
                                    .extensions = { ".toy" },
                                    .fenceTags = { "toy" },
                                    .highlight = firstCharacterHighlighter() })
                .has_value());

    auto const text = StyledText::fromMarkdown("```cpp\nint x;\n```\n", 0, nullptr, &registry);

    CHECK(spansOfLineContaining(text, "int x;").size() > 1);
}

// ============================================================================
// Characterization: the whole of fromMarkdown()'s output, span by span
// ============================================================================

namespace
{
/// @brief A compact, comparable spelling of a colour: "-" for none, "iN" for an index, "#rrggbb" for RGB.
auto colorSignature(Color const& color) -> std::string
{
    if (auto const* const index = std::get_if<std::uint8_t>(&color))
        return std::format("i{}", *index);
    if (auto const* const rgb = std::get_if<RgbColor>(&color))
        return std::format("#{:02x}{:02x}{:02x}", rgb->r, rgb->g, rgb->b);
    return "-";
}

/// @brief A compact, comparable spelling of a style: its colours and the attribute letters it sets.
auto styleSignature(Style const& style) -> std::string
{
    auto flags = std::string {};
    flags += style.bold ? "b" : "";
    flags += style.italic ? "i" : "";
    flags += style.underline ? "u" : "";
    flags += style.dim ? "d" : "";
    return std::format("{}/{}/{}", colorSignature(style.fg), colorSignature(style.bg), flags);
}

/// @brief Every line of @p text as "[span|style]...\n", so a whole rendering compares as one value.
auto dumpStyledText(StyledText const& text) -> std::string
{
    auto dumped = std::string {};
    for (auto const& line: text.lines())
    {
        for (auto const& span: line)
            dumped += std::format("[{}|{}]", span.text, styleSignature(span.style));
        dumped += '\n';
    }
    return dumped;
}
} // namespace

TEST_CASE("StyledText.fromMarkdown.characterizes_prose_blocks")
{
    auto const text = StyledText::fromMarkdown("# One\n"
                                               "## Two\n"
                                               "### Three\n"
                                               "#### Four\n"
                                               "#nospace\n"
                                               "\n"
                                               "> quoted **bold** `code` [l](u) *it*\n"
                                               ">tight\n"
                                               "- dash **b**\n"
                                               "* star\n"
                                               "+ plus\n"
                                               "1. one\n"
                                               "2) two\n"
                                               "  - indented\n"
                                               "-nospace\n"
                                               "para *it* __bb__ [link](url) `unterminated\n"
                                               "**open *x\n"
                                               "last line");
    CHECK(
        dumpStyledText(text)
        == std::string {
            "[One|-/-/b]\n"
            "[Two|-/-/bu]\n"
            "[Three|-/-/b]\n"
            "[Four|-/-/b]\n"
            "[#nospace|-/-/]\n"
            "\n"
            "[│ |-/-/id][quoted |-/-/id][bold|-/-/id][ |-/-/id][code|-/#323440/][ |-/-/id][l|#00b4d8/-/u][ "
            "|-/-/id][it|-/-/id]\n"
            "[│ |-/-/id][tight|-/-/id]\n"
            "[- |#00b400/-/][dash |-/-/][b|-/-/b]\n"
            "[* |#00b400/-/][star|-/-/]\n"
            "[+ |#00b400/-/][plus|-/-/]\n"
            "[1. |#00b400/-/][one|-/-/]\n"
            "[2) |#00b400/-/][two|-/-/]\n"
            "[ |#00b400/-/][indented|-/-/]\n"
            "[-nospace|-/-/]\n"
            "[para |-/-/][it|-/-/i][ |-/-/][bb|-/-/b][ |-/-/][link|#00b4d8/-/u][ |-/-/][`unterminated|-/-/]\n"
            "[|-/-/i][open |-/-/][*x|-/-/]\n"
            "[last line|-/-/]\n" });
}

TEST_CASE("StyledText.fromMarkdown.characterizes_code_blocks")
{
    auto const text = StyledText::fromMarkdown("```cpp\n"
                                               "int x = 1; // c\n"
                                               "```\n"
                                               "~~~\n"
                                               "| not | a table |\n"
                                               "# not a heading\n"
                                               "~~~\n"
                                               "````\n"
                                               "```\n"
                                               "still code\n"
                                               "`````\n"
                                               "after\n"
                                               "```nolang\n"
                                               "unterminated");
    CHECK(dumpStyledText(text)
          == std::string { "\n"
                           "[int|#c678dd/#323440/][ x |#dcdcdc/#323440/][=|#56b6c2/#323440/][ "
                           "|#dcdcdc/#323440/][1|#d19a66/#323440/][;|#abb2bf/#323440/][ "
                           "|#dcdcdc/#323440/][// c|#7f848e/#323440/]\n"
                           "\n"
                           "\n"
                           "[| not | a table ||-/#323440/]\n"
                           "[# not a heading|-/#323440/]\n"
                           "\n"
                           "\n"
                           "[```|-/#323440/]\n"
                           "[still code|-/#323440/]\n"
                           "\n"
                           "[after|-/-/]\n"
                           "\n"
                           "[unterminated|-/#323440/]\n" });
}

TEST_CASE("StyledText.fromMarkdown.characterizes_tables")
{
    auto const text = StyledText::fromMarkdown("| Left | Mid | **Right** |\n"
                                               "|:-----|:---:|------:|\n"
                                               "| `c` | *i* | x |\n"
                                               "| short |\n"
                                               "| a | b | c | extra |\n"
                                               "# after table\n"
                                               "| no | sep |\n"
                                               "| still | none |\n"
                                               "plain\n"
                                               "|---|---|\n"
                                               "| headless | row |\n"
                                               "\n"
                                               "| H |\n"
                                               "|---|\n"
                                               "| end |");
    CHECK(dumpStyledText(text)
          == std::string { "[╭───────┬─────┬───────╮|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][Left |-/-/b][ |-/-/][│|-/-/d][ |-/-/][Mid|-/-/b][ "
                           "|-/-/][│|-/-/d][ |-/-/][Right|-/-/b][ |-/-/][│|-/-/d]\n"
                           "[├───────┼─────┼───────┤|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][c|-/-/][  |-/-/][ |-/-/][│|-/-/d][ |-/-/][i|-/-/i][ "
                           "|-/-/][│|-/-/d][ |-/-/][    x|-/-/][ |-/-/][│|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][short|-/-/][ |-/-/][│|-/-/d][ |-/-/][   |-/-/][ "
                           "|-/-/][│|-/-/d][ |-/-/][     |-/-/][ |-/-/][│|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][a    |-/-/][ |-/-/][│|-/-/d][ |-/-/][ b |-/-/][ "
                           "|-/-/][│|-/-/d][ |-/-/][    c|-/-/][ |-/-/][│|-/-/d]\n"
                           "[╰───────┴─────┴───────╯|-/-/d]\n"
                           "[after table|-/-/b]\n"
                           "[| no | sep ||-/-/]\n"
                           "[| still | none ||-/-/]\n"
                           "[plain|-/-/]\n"
                           "[╭╮|-/-/d]\n"
                           "[│|-/-/d]\n"
                           "[├┤|-/-/d]\n"
                           "[│|-/-/d]\n"
                           "[╰╯|-/-/d]\n"
                           "\n"
                           "[╭─────╮|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][H  |-/-/b][ |-/-/][│|-/-/d]\n"
                           "[├─────┤|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][end|-/-/][ |-/-/][│|-/-/d]\n"
                           "[╰─────╯|-/-/d]\n" });
}

TEST_CASE("StyledText.fromMarkdown.characterizes_wrapping")
{
    auto const text = StyledText::fromMarkdown("a paragraph that is long enough to wrap\n"
                                               "| wide table cell | another |\n"
                                               "|---|---|\n"
                                               "| x | y |\n"
                                               "| unseparated row that wraps |\n"
                                               "\n"
                                               "```\n"
                                               "code line that is long too\n"
                                               "```\n",
                                               10);
    CHECK(dumpStyledText(text)
          == std::string { "[a |-/-/]\n"
                           "[paragraph |-/-/]\n"
                           "[that |-/-/][is |-/-/]\n"
                           "[long |-/-/]\n"
                           "[enough |-/-/][to |-/-/]\n"
                           "[wrap|-/-/]\n"
                           "[╭────────────────────────────┬─────────╮|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][wide table cell           |-/-/b][ |-/-/][│|-/-/d][ "
                           "|-/-/][another|-/-/b][ |-/-/][│|-/-/d]\n"
                           "[├────────────────────────────┼─────────┤|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][x                         |-/-/][ |-/-/][│|-/-/d][ |-/-/][y    "
                           "  |-/-/][ |-/-/][│|-/-/d]\n"
                           "[│|-/-/d][ |-/-/][unseparated row that wraps|-/-/][ |-/-/][│|-/-/d][ |-/-/][     "
                           "  |-/-/][ |-/-/][│|-/-/d]\n"
                           "[╰────────────────────────────┴─────────╯|-/-/d]\n"
                           "\n"
                           "\n"
                           "[code |-/#323440/][line |-/#323440/]\n"
                           "[that |-/#323440/][is |-/#323440/]\n"
                           "[long |-/#323440/][too|-/#323440/]\n"
                           "\n" });
}

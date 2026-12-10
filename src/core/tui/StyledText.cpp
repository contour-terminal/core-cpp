// SPDX-License-Identifier: Apache-2.0
#include <core/tui/StyledText.hpp>

#include <core/tui/Box.hpp>
#include <core/tui/Canvas.hpp>
#include <core/tui/GenericSyntaxHighlighter.hpp>
#include <core/tui/MarkdownRenderer.hpp>
#include <core/tui/MarkdownTable.hpp>
#include <core/tui/Theme.hpp>
#include <core/tui/Unicode.hpp>

#include <libunicode/utf8_grapheme_segmenter.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace core::tui
{

namespace
{
    /// @brief Extracts the language tag from a code fence line (e.g. "cpp" from "```cpp").
    auto extractFenceLanguage(std::string_view line) -> std::string_view
    {
        auto pos = std::size_t { 0 };
        while (pos < line.size() && pos < 3 && line[pos] == ' ')
            ++pos;
        if (pos < line.size() && (line[pos] == '`' || line[pos] == '~'))
        {
            auto const fenceChar = line[pos];
            while (pos < line.size() && line[pos] == fenceChar)
                ++pos;
        }
        while (pos < line.size() && line[pos] == ' ')
            ++pos;
        auto const tagStart = pos;
        while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t')
            ++pos;
        return line.substr(tagStart, pos - tagStart);
    }

    /// @brief Checks if a line is a code fence (``` or ~~~, optionally with language tag).
    auto detectCodeFence(std::string_view line) -> std::string_view
    {
        auto pos = std::size_t { 0 };
        while (pos < line.size() && pos < 3 && line[pos] == ' ')
            ++pos;

        if (pos >= line.size())
            return {};

        auto const fenceChar = line[pos];
        if (fenceChar != '`' && fenceChar != '~')
            return {};

        auto const fenceStart = pos;
        while (pos < line.size() && line[pos] == fenceChar)
            ++pos;

        if (pos - fenceStart >= 3)
            return line.substr(fenceStart, pos - fenceStart);

        return {};
    }

    /// @brief Counts the heading level (number of leading '#' chars).
    auto detectHeadingLevel(std::string_view line) -> int
    {
        auto level = 0;
        while (std::cmp_less(level, line.size()) && level < 6 && line[static_cast<std::size_t>(level)] == '#')
            ++level;
        if (level > 0 && std::cmp_less(level, line.size()) && line[static_cast<std::size_t>(level)] == ' ')
            return level;
        return 0;
    }

    /// @brief Checks if a line starts with a list marker.
    auto detectListMarker(std::string_view line) -> std::size_t
    {
        auto pos = std::size_t { 0 };
        while (pos < line.size() && line[pos] == ' ')
            ++pos;

        if (pos >= line.size())
            return 0;

        if ((line[pos] == '-' || line[pos] == '*' || line[pos] == '+') && pos + 1 < line.size()
            && line[pos + 1] == ' ')
            return pos + 2;

        auto const digitStart = pos;
        while (pos < line.size() && line[pos] >= '0' && line[pos] <= '9')
            ++pos;
        if (pos > digitStart && pos < line.size() && (line[pos] == '.' || line[pos] == ')')
            && pos + 1 < line.size() && line[pos + 1] == ' ')
            return pos + 2;

        return 0;
    }

    /// @brief Checks if a line starts with a blockquote marker (>).
    auto detectBlockquote(std::string_view line) -> std::size_t
    {
        if (!line.empty() && line[0] == '>')
        {
            if (line.size() > 1 && line[1] == ' ')
                return 2;
            return 1;
        }
        return 0;
    }

    /// @brief Calculates display width of a string.
    int displayWidth(std::string_view text)
    {
        int width = 0;
        auto segmenter = unicode::utf8_grapheme_segmenter(text);
        for (auto const& cluster: segmenter)
            width += graphemeClusterWidth(cluster);
        return width;
    }

    /// @brief Parses inline markdown elements and returns styled spans.
    std::vector<StyledSpan> parseInlineMarkdown(std::string_view text, MarkdownTheme const& theme)
    {
        std::vector<StyledSpan> spans;
        auto pos = std::size_t { 0 };

        while (pos < text.size())
        {
            // Inline code: `...`
            if (text[pos] == '`')
            {
                auto const endTick = text.find('`', pos + 1);
                if (endTick != std::string_view::npos)
                {
                    spans.push_back({ .text = std::string(text.substr(pos + 1, endTick - pos - 1)),
                                      .style = theme.codeInline });
                    pos = endTick + 1;
                    continue;
                }
            }

            // Bold: **...**
            if (pos + 1 < text.size() && text[pos] == '*' && text[pos + 1] == '*')
            {
                auto const endBold = text.find("**", pos + 2);
                if (endBold != std::string_view::npos)
                {
                    spans.push_back({ .text = std::string(text.substr(pos + 2, endBold - pos - 2)),
                                      .style = theme.bold });
                    pos = endBold + 2;
                    continue;
                }
            }

            // Italic: *...*
            if (text[pos] == '*')
            {
                auto const endItalic = text.find('*', pos + 1);
                if (endItalic != std::string_view::npos)
                {
                    spans.push_back({ .text = std::string(text.substr(pos + 1, endItalic - pos - 1)),
                                      .style = theme.italic });
                    pos = endItalic + 1;
                    continue;
                }
            }

            // Bold: __...__
            if (pos + 1 < text.size() && text[pos] == '_' && text[pos + 1] == '_')
            {
                auto const endBold = text.find("__", pos + 2);
                if (endBold != std::string_view::npos)
                {
                    spans.push_back({ .text = std::string(text.substr(pos + 2, endBold - pos - 2)),
                                      .style = theme.bold });
                    pos = endBold + 2;
                    continue;
                }
            }

            // Link: [text](url)
            if (text[pos] == '[')
            {
                auto const endBracket = text.find(']', pos + 1);
                if (endBracket != std::string_view::npos && endBracket + 1 < text.size()
                    && text[endBracket + 1] == '(')
                {
                    auto const endParen = text.find(')', endBracket + 2);
                    if (endParen != std::string_view::npos)
                    {
                        auto const linkText = text.substr(pos + 1, endBracket - pos - 1);
                        spans.push_back({ .text = std::string(linkText), .style = theme.link });
                        pos = endParen + 1;
                        continue;
                    }
                }
            }

            // Regular character - find the next special character
            auto const nextSpecial = text.find_first_of("`*_[", pos + 1);
            auto const end = (nextSpecial != std::string_view::npos) ? nextSpecial : text.size();
            spans.push_back({ .text = std::string(text.substr(pos, end - pos)), .style = {} });
            pos = end;
        }

        return spans;
    }

    /// @brief Whether a line fromMarkdown() produces may be word-wrapped to the requested width.
    enum class LineWrapping : std::uint8_t
    {
        Keep,    ///< Emitted as is: a table line, whose borders a wrap would break.
        ToWidth, ///< Word-wrapped when a maximum width is given.
    };

    /// @brief One line produced from the markdown source, and whether it may be wrapped.
    struct ProducedLine
    {
        StyledLine line;       ///< The styled content.
        LineWrapping wrapping; ///< Whether it may be word-wrapped.
    };

    /// @brief Splits @p text at '\n'; a trailing newline does not start another line.
    auto splitLines(std::string_view text) -> std::vector<std::string_view>
    {
        auto lines = std::vector<std::string_view> {};
        auto pos = std::size_t { 0 };
        while (pos < text.size())
        {
            auto const lineEnd = text.find('\n', pos);
            auto const end = (lineEnd != std::string_view::npos) ? lineEnd : text.size();
            lines.push_back(text.substr(pos, end - pos));
            pos = (lineEnd != std::string_view::npos) ? lineEnd + 1 : text.size();
        }
        return lines;
    }

    /// @brief Whether a span carries no colour of its own, so a block style may replace it.
    /// @param style The span's style.
    /// @return Whether @p style sets neither a foreground nor a background colour.
    auto hasNoColor(Style const& style) -> bool
    {
        return std::holds_alternative<std::monostate>(style.fg)
               && std::holds_alternative<std::monostate>(style.bg);
    }

    /// @brief Whether a span carries no foreground colour and no emphasis, so a cell style may replace it.
    /// @param style The span's style.
    /// @return Whether @p style sets no foreground colour and none of bold, italic and dim.
    auto hasNoEmphasis(Style const& style) -> bool
    {
        return std::holds_alternative<std::monostate>(style.fg) && !style.bold && !style.italic && !style.dim;
    }

    /// @brief Appends the inline-markdown spans of @p text to @p line, giving every span that
    ///        @p isPlain accepts the style @p plainStyle instead of its own.
    /// @param line The line to append to.
    /// @param text The inline markdown.
    /// @param theme The theme the inline spans are styled with.
    /// @param isPlain Which spans count as plain text.
    /// @param plainStyle The style plain spans take.
    void appendRestyledInline(StyledLine& line,
                              std::string_view text,
                              MarkdownTheme const& theme,
                              auto (*isPlain)(Style const&)->bool,
                              Style const& plainStyle)
    {
        for (auto& span: parseInlineMarkdown(text, theme))
        {
            if (isPlain(span.style))
                span.style = plainStyle;
            line.push_back(std::move(span));
        }
    }

    /// @brief The theme's style for each heading level; a level beyond the table takes the last row.
    constexpr auto HeadingStyles = std::array<Style MarkdownTheme::*, 3> { &MarkdownTheme::heading1,
                                                                           &MarkdownTheme::heading2,
                                                                           &MarkdownTheme::heading3 };

    /// @brief Detects a heading for ProseBlockRules; the marker it reports is the heading's level.
    /// @param line The source line.
    /// @return The heading's level ("## " is level 2), or 0 when @p line is not a heading.
    auto detectHeadingMarker(std::string_view line) -> std::size_t
    {
        return static_cast<std::size_t>(detectHeadingLevel(line));
    }

    /// @brief Renders a heading line: its text, without the marker, in its level's style.
    /// @param line The source line.
    /// @param level The heading level, as detectHeadingMarker() measured it.
    /// @param theme The theme to style with.
    auto renderHeading(std::string_view line, std::size_t level, MarkdownTheme const& theme) -> StyledLine
    {
        auto const styleIndex = std::min(level, HeadingStyles.size()) - 1;
        return { { .text = std::string(line.substr(level + 1)), .style = theme.*HeadingStyles[styleIndex] } };
    }

    /// @brief Renders a blockquote line: a vertical bar, then its inline markdown, uncoloured spans
    ///        in the blockquote style.
    /// @param line The source line.
    /// @param markerLength The length of its "> " marker.
    /// @param theme The theme to style with.
    auto renderBlockquote(std::string_view line, std::size_t markerLength, MarkdownTheme const& theme)
        -> StyledLine
    {
        // U+2502 BOX DRAWINGS LIGHT VERTICAL
        auto styledLine = StyledLine { { .text = "\xe2\x94\x82 ", .style = theme.blockquote } };
        appendRestyledInline(styledLine, line.substr(markerLength), theme, &hasNoColor, theme.blockquote);
        return styledLine;
    }

    /// @brief Renders a list item: its marker in the list-marker style, then its inline markdown.
    /// @param line The source line.
    /// @param markerLength Where the item's text starts, past the marker and its space.
    /// @param theme The theme to style with.
    auto renderListItem(std::string_view line, std::size_t markerLength, MarkdownTheme const& theme)
        -> StyledLine
    {
        auto const markerEnd = line.find(' ', 0);
        if (markerEnd == std::string_view::npos || markerEnd >= markerLength)
            return parseInlineMarkdown(line, theme);
        auto styledLine =
            StyledLine { { .text = std::string(line.substr(0, markerEnd + 1)), .style = theme.listMarker } };
        std::ranges::move(parseInlineMarkdown(line.substr(markerLength), theme),
                          std::back_inserter(styledLine));
        return styledLine;
    }

    /// @brief A block a prose line can open: how to recognize its marker, and how to render it.
    struct ProseBlockRule
    {
        /// The marker's length (for a heading, its level), or 0 when the line is not this block.
        auto (*detect)(std::string_view line) -> std::size_t;
        /// Renders the line, given what detect() returned.
        auto (*render)(std::string_view line, std::size_t marker, MarkdownTheme const& theme) -> StyledLine;
    };

    /// @brief The blocks a prose line is tried against, in order; a line none matches is a paragraph.
    constexpr auto ProseBlockRules = std::array<ProseBlockRule, 3> {
        ProseBlockRule { .detect = &detectHeadingMarker, .render = &renderHeading },
        ProseBlockRule { .detect = &detectBlockquote, .render = &renderBlockquote },
        ProseBlockRule { .detect = &detectListMarker, .render = &renderListItem },
    };

    /// @brief Renders a non-empty line outside code blocks and tables: a heading, blockquote, list
    ///        item or paragraph.
    /// @param line The source line.
    /// @param theme The theme to style with.
    /// @return The line as the first ProseBlockRules row that detects a marker renders it, or as a
    ///         paragraph when none does.
    auto renderProseLine(std::string_view line, MarkdownTheme const& theme) -> StyledLine
    {
        for (auto const& rule: ProseBlockRules)
            if (auto const marker = rule.detect(line); marker > 0)
                return rule.render(line, marker, theme);
        return parseInlineMarkdown(line, theme);
    }

    /// @brief Styles a code line run by run, each run of one highlight category in its colour on
    ///        the code-block style.
    /// @param line The code line.
    /// @param highlights The category of each byte; bytes past its end are Default.
    /// @param codeBlock The style each run is based on.
    auto styleHighlightRuns(std::string_view line, HighlightMap const& highlights, Style const& codeBlock)
        -> StyledLine
    {
        auto const categoryAt = [&](std::size_t pos) {
            return (pos < highlights.size()) ? highlights[pos] : HighlightCategory::Default;
        };
        auto const& colors = currentTheme();
        auto styledLine = StyledLine {};
        auto runStart = std::size_t { 0 };
        while (runStart < line.size())
        {
            auto const category = categoryAt(runStart);
            auto runEnd = runStart + 1;
            while (runEnd < line.size() && runEnd < highlights.size() && highlights[runEnd] == category)
                ++runEnd;
            auto style = codeBlock;
            style.fg = categoryColor(category, colors);
            styledLine.push_back(
                { .text = std::string(line.substr(runStart, runEnd - runStart)), .style = style });
            runStart = runEnd;
        }
        return styledLine;
    }

    /// @brief An open fenced code block.
    struct FencedCodeBlock
    {
        std::string fence;    ///< The opening fence; a fence at least as long closes the block.
        LanguageId language;  ///< The language its fence tag names, or None.
        HighlightState state; ///< The highlighter's state carried from the previous line.
    };

    /// @brief The header, alignments and rows of buffered table lines, at least one of them a separator.
    /// @param lines The buffered lines: the one before the first separator is the header row, those
    ///              after it the data rows.
    /// @return The table, as many columns wide as the header (none without one), each row padded or
    ///         cut to that width.
    auto parseBufferedTable(std::span<std::string const> lines) -> ParsedTable
    {
        auto const separator =
            std::ranges::find_if(lines, [](std::string const& line) { return detectTableSeparator(line); });
        auto const separatorIndex = static_cast<std::size_t>(std::ranges::distance(lines.begin(), separator));

        auto table = ParsedTable {};
        if (separatorIndex > 0)
            table.headers = splitTableRow(lines[separatorIndex - 1]);
        table.alignments = parseTableAlignments(lines[separatorIndex]);
        table.columnCount = table.headers.size();
        for (auto const& line: lines.subspan(separatorIndex + 1))
        {
            auto cells = splitTableRow(line);
            cells.resize(table.columnCount);
            table.rows.push_back(std::move(cells));
        }
        table.alignments.resize(table.columnCount, TableAlignment::Left);
        return table;
    }

    /// @brief A parsed table with what drawing it needs: its column widths, borders and theme.
    struct TableLayout
    {
        ParsedTable table;          ///< The cells and alignments.
        std::vector<int> widths;    ///< Each column's content width.
        BorderChars border;         ///< The box-drawing characters.
        MarkdownTheme const& theme; ///< The theme to style with.
    };

    /// @brief A horizontal border line of the table, from @p left over each column to @p right.
    /// @param layout The table.
    /// @param left The leftmost character.
    /// @param mid The character between two columns.
    /// @param right The rightmost character.
    auto tableBorderLine(TableLayout const& layout,
                         std::string_view left,
                         std::string_view mid,
                         std::string_view right) -> StyledLine
    {
        auto borderText = std::string(left);
        for (auto const column: std::views::iota(0uz, layout.table.columnCount))
        {
            for ([[maybe_unused]] auto const _: std::views::iota(0, layout.widths[column] + 2))
                borderText.append(layout.border.horizontal);
            if (column + 1 < layout.table.columnCount)
                borderText.append(mid);
        }
        borderText.append(right);
        return { { .text = std::move(borderText), .style = layout.theme.tableBorder } };
    }

    /// @brief A row line of the table: each cell aligned to its column and padded, between borders.
    /// @param layout The table.
    /// @param cells The row's cell texts; missing cells are empty.
    /// @param cellStyle The style a cell's unemphasized spans take.
    auto tableRowLine(TableLayout const& layout,
                      std::vector<std::string> const& cells,
                      Style const& cellStyle) -> StyledLine
    {
        auto const vertical = std::string(layout.border.vertical);
        auto styledLine = StyledLine { { .text = vertical, .style = layout.theme.tableBorder } };
        for (auto const column: std::views::iota(0uz, layout.table.columnCount))
        {
            auto const& text = (column < cells.size()) ? cells[column] : std::string {};
            auto const aligned = alignCell(text, layout.widths[column], layout.table.alignments[column]);
            styledLine.push_back({ .text = " ", .style = {} });
            appendRestyledInline(styledLine, aligned, layout.theme, &hasNoEmphasis, cellStyle);
            styledLine.push_back({ .text = " ", .style = {} });
            styledLine.push_back({ .text = vertical, .style = layout.theme.tableBorder });
        }
        return styledLine;
    }

    /// @brief Draws buffered table lines, at least one of them a separator, as a bordered table.
    /// @param lines The buffered table lines.
    /// @param theme The theme to style with.
    /// @param out Receives the table's lines, none of them wrappable.
    void renderTable(std::span<std::string const> lines,
                     MarkdownTheme const& theme,
                     std::vector<ProducedLine>& out)
    {
        auto table = parseBufferedTable(lines);
        auto widths = computeColumnWidths(table);
        auto const layout = TableLayout { .table = std::move(table),
                                          .widths = std::move(widths),
                                          .border = BorderChars::fromStyle(BorderStyle::Rounded),
                                          .theme = theme };
        auto const& border = layout.border;
        auto const emit = [&](StyledLine line) {
            out.push_back({ .line = std::move(line), .wrapping = LineWrapping::Keep });
        };

        emit(tableBorderLine(layout, border.topLeft, border.topT, border.topRight));
        emit(tableRowLine(layout, layout.table.headers, theme.tableHeader));
        emit(tableBorderLine(layout, border.leftT, border.cross, border.rightT));
        for (auto const& row: layout.table.rows)
            emit(tableRowLine(layout, row, theme.tableCell));
        emit(tableBorderLine(layout, border.bottomLeft, border.bottomT, border.bottomRight));
    }

    /// @brief Converts markdown to styled lines one source line at a time.
    ///
    /// The state between lines is an open fenced code block, or the table rows buffered until the
    /// first line that is not one, since a table is laid out only once all its rows are known.
    class MarkdownLineConverter
    {
      public:
        /// @param theme The theme to style with.
        /// @param highlighters The languages a code fence may name beyond the built-in ones, or nullptr.
        /// @param out Receives every produced line, in order.
        MarkdownLineConverter(MarkdownTheme const& theme,
                              SyntaxHighlighterRegistry const* highlighters,
                              std::vector<ProducedLine>& out):
            _theme { theme }, _highlighters { highlighters }, _out { out }
        {
        }

        /// @brief Converts the next source line.
        void feed(std::string_view line)
        {
            if (!_codeBlock)
            {
                if (detectTableRow(line))
                {
                    _tableLines.emplace_back(line);
                    return;
                }
                flushTable();
            }
            _out.push_back({ .line = convertLine(line), .wrapping = LineWrapping::ToWidth });
        }

        /// @brief Ends the input, drawing a table still being buffered.
        void finish() { flushTable(); }

      private:
        /// @brief Converts a line that is not a table row.
        auto convertLine(std::string_view line) -> StyledLine
        {
            if (_codeBlock)
                return convertCodeLine(line);
            if (auto const fence = detectCodeFence(line); !fence.empty())
            {
                _codeBlock = FencedCodeBlock {
                    .fence = std::string(fence),
                    .language = detectLanguageFromFenceTag(extractFenceLanguage(line), _highlighters),
                    .state = HighlightState::Normal,
                };
                return {};
            }
            if (line.empty())
                return {};
            return renderProseLine(line, _theme);
        }

        /// @brief Converts a line inside the open code block, or closes it on a long enough fence.
        auto convertCodeLine(std::string_view line) -> StyledLine
        {
            auto const fence = detectCodeFence(line);
            if (!fence.empty() && fence.size() >= _codeBlock->fence.size())
            {
                _codeBlock.reset();
                return {};
            }
            if (_codeBlock->language == LanguageId::None)
                return { { .text = std::string(line), .style = _theme.codeBlock } };
            auto [highlights, nextState] =
                highlightLine(line, _codeBlock->language, _codeBlock->state, _highlighters);
            _codeBlock->state = nextState;
            return styleHighlightRuns(line, highlights, _theme.codeBlock);
        }

        /// @brief Draws the buffered table rows, as a table when one of them is a separator and as
        ///        paragraphs otherwise.
        void flushTable()
        {
            if (_tableLines.empty())
                return;
            if (std::ranges::any_of(_tableLines,
                                    [](std::string const& line) { return detectTableSeparator(line); }))
                renderTable(_tableLines, _theme, _out);
            else
                for (auto const& line: _tableLines)
                    _out.push_back(
                        { .line = parseInlineMarkdown(line, _theme), .wrapping = LineWrapping::ToWidth });
            _tableLines.clear();
        }

        MarkdownTheme const& _theme;
        SyntaxHighlighterRegistry const* _highlighters;
        std::vector<ProducedLine>& _out;
        std::optional<FencedCodeBlock> _codeBlock;
        std::vector<std::string> _tableLines;
    };

} // namespace

StyledText StyledText::fromPlainText(std::string_view text, int maxWidth, Style baseStyle)
{
    StyledText result;

    auto pos = std::size_t { 0 };
    while (pos < text.size())
    {
        auto const lineEnd = text.find('\n', pos);
        auto const line =
            (lineEnd != std::string_view::npos) ? text.substr(pos, lineEnd - pos) : text.substr(pos);

        StyledLine styledLine;
        styledLine.push_back({ .text = std::string(line), .style = baseStyle });

        if (maxWidth > 0)
        {
            auto wrapped = wrapLine(styledLine, maxWidth);
            for (auto& wrappedLine: wrapped)
                result.addLine(std::move(wrappedLine));
        }
        else
        {
            result.addLine(std::move(styledLine));
        }

        pos = (lineEnd != std::string_view::npos) ? lineEnd + 1 : text.size();
    }

    // Handle trailing newline (empty line)
    if (!text.empty() && text.back() == '\n')
        result.addLine({});

    return result;
}

StyledText StyledText::fromMarkdown(std::string_view markdown,
                                    int maxWidth,
                                    MarkdownTheme const* theme,
                                    SyntaxHighlighterRegistry const* highlighters)
{
    static auto const defaultTheme = MarkdownRenderer::defaultTheme();

    auto produced = std::vector<ProducedLine> {};
    auto converter = MarkdownLineConverter { theme ? *theme : defaultTheme, highlighters, produced };
    for (auto const line: splitLines(markdown))
        converter.feed(line);
    converter.finish();

    StyledText result;
    for (auto& [line, wrapping]: produced)
    {
        if (wrapping == LineWrapping::ToWidth && maxWidth > 0 && !line.empty())
        {
            for (auto& wrappedLine: wrapLine(line, maxWidth))
                result.addLine(std::move(wrappedLine));
        }
        else
        {
            result.addLine(std::move(line));
        }
    }
    return result;
}

void StyledText::renderTo(Canvas& canvas, int startLine, int lineCount) const
{
    int const linesToRender = (lineCount < 0)
                                  ? static_cast<int>(_lines.size()) - startLine
                                  : std::min(lineCount, static_cast<int>(_lines.size()) - startLine);

    for (auto const i: std::views::iota(0, std::min(linesToRender, canvas.height())))
    {
        int const lineIdx = startLine + i;
        if (lineIdx < 0 || std::cmp_greater_equal(lineIdx, _lines.size()))
            continue;

        auto const& line = _lines[static_cast<std::size_t>(lineIdx)];
        int col = 0;
        for (auto const& span: line)
        {
            col += canvas.putString(i, col, span.text, span.style);
        }
    }
}

void StyledText::clear()
{
    _lines.clear();
    _maxLineWidth = 0;
}

void StyledText::addLine(StyledLine line)
{
    int const width = lineWidth(line);
    _maxLineWidth = std::max(width, _maxLineWidth);
    _lines.push_back(std::move(line));
}

int StyledText::lineWidth(StyledLine const& line)
{
    int width = 0;
    for (auto const& span: line)
        width += displayWidth(span.text);
    return width;
}

std::vector<StyledLine> StyledText::wrapLine(StyledLine const& line, int maxWidth)
{
    if (maxWidth <= 0 || lineWidth(line) <= maxWidth)
        return { line };

    std::vector<StyledLine> result;
    StyledLine currentLine;
    int currentWidth = 0;

    for (auto const& span: line)
    {
        // Simple word-based wrapping within each span
        auto text = std::string_view(span.text);
        auto pos = std::size_t { 0 };

        while (pos < text.size())
        {
            // Find next word boundary
            auto wordEnd = text.find(' ', pos);
            if (wordEnd == std::string_view::npos)
                wordEnd = text.size();

            auto word = text.substr(pos, wordEnd - pos);
            auto wordWidth = displayWidth(word);

            // Include trailing space if present
            bool const hasSpace = (wordEnd < text.size());
            if (hasSpace)
            {
                wordEnd++;
                wordWidth++;
            }

            // Check if word fits on current line
            if (currentWidth + wordWidth > maxWidth && currentWidth > 0)
            {
                // Start new line
                result.push_back(std::move(currentLine));
                currentLine = {};
                currentWidth = 0;
            }

            // Add word to current line
            if (hasSpace)
                currentLine.push_back(
                    { .text = std::string(text.substr(pos, wordEnd - pos)), .style = span.style });
            else
                currentLine.push_back({ .text = std::string(word), .style = span.style });
            currentWidth += wordWidth;
            pos = wordEnd;
        }
    }

    if (!currentLine.empty())
        result.push_back(std::move(currentLine));

    return result;
}

} // namespace core::tui

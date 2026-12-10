// SPDX-License-Identifier: Apache-2.0
#include <core/tui/MarkdownRenderer.hpp>

#include <core/tui/Box.hpp>
#include <core/tui/GenericSyntaxHighlighter.hpp>
#include <core/tui/ImageProvider.hpp>
#include <core/tui/MarkdownHtml.hpp>
#include <core/tui/MarkdownInline.hpp>
#include <core/tui/MarkdownTable.hpp>
#include <core/tui/Theme.hpp>
#include <core/tui/Unicode.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core::tui
{

namespace
{
    /// @brief Checks if a line is a code fence (``` or ~~~, optionally with language tag).
    /// @param line The line to check.
    /// @return The fence string if it's a code fence, empty string otherwise.
    auto detectCodeFence(std::string_view line) -> std::string_view
    {
        auto pos = std::size_t { 0 };
        // Skip leading whitespace (up to 3 spaces)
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

    /// @brief Extracts the language tag from a code fence line (e.g. "cpp" from "```cpp").
    /// @param line The fence line.
    /// @return The language tag, or empty if none.
    auto extractFenceLanguage(std::string_view line) -> std::string_view
    {
        auto pos = std::size_t { 0 };
        // Skip leading whitespace (up to 3 spaces)
        while (pos < line.size() && pos < 3 && line[pos] == ' ')
            ++pos;
        // Skip fence characters
        if (pos < line.size() && (line[pos] == '`' || line[pos] == '~'))
        {
            auto const fenceChar = line[pos];
            while (pos < line.size() && line[pos] == fenceChar)
                ++pos;
        }
        // Skip whitespace between fence and language tag
        while (pos < line.size() && line[pos] == ' ')
            ++pos;
        // Extract language tag (everything until whitespace or end of line)
        auto const tagStart = pos;
        while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t')
            ++pos;
        return line.substr(tagStart, pos - tagStart);
    }

    /// @brief Counts the heading level (number of leading '#' chars).
    /// @param line The line to check.
    /// @return Heading level (1-6), or 0 if not a heading.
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
    /// @param line The line to check.
    /// @return The number of characters consumed by the marker (0 if not a list item).
    auto detectListMarker(std::string_view line) -> std::size_t
    {
        auto pos = std::size_t { 0 };
        // Skip leading whitespace
        while (pos < line.size() && line[pos] == ' ')
            ++pos;

        if (pos >= line.size())
            return 0;

        // Unordered: - or * or +
        if ((line[pos] == '-' || line[pos] == '*' || line[pos] == '+') && pos + 1 < line.size()
            && line[pos + 1] == ' ')
            return pos + 2;

        // Ordered: digits followed by . or )
        auto const digitStart = pos;
        while (pos < line.size() && line[pos] >= '0' && line[pos] <= '9')
            ++pos;
        if (pos > digitStart && pos < line.size() && (line[pos] == '.' || line[pos] == ')')
            && pos + 1 < line.size() && line[pos + 1] == ' ')
            return pos + 2;

        return 0;
    }

    /// @brief Checks if a line starts with a blockquote marker (>).
    /// @param line The line to check.
    /// @return The number of characters consumed (0 if not a blockquote).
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

} // namespace

MarkdownRenderer::MarkdownRenderer(TerminalOutput& output,
                                   MarkdownTheme theme,
                                   SyntaxHighlighterRegistry const* highlighters):
    _output(output), _theme(theme), _highlighters(highlighters)
{
}

void MarkdownRenderer::setFullWidthMode(bool enabled) noexcept
{
    _fullWidthMode = enabled;
}

void MarkdownRenderer::setMaxWidth(int width) noexcept
{
    _maxWidth = width;
}

void MarkdownRenderer::setTableRenderStyle(TableRenderStyle style) noexcept
{
    _tableRenderStyle = style;
}

void MarkdownRenderer::setIndent(int columns) noexcept
{
    _indent = std::max(0, columns);
}

void MarkdownRenderer::setCellStyleCallback(CellStyleFn fn)
{
    _cellStyleFn = std::move(fn);
}

void MarkdownRenderer::setImageProvider(ImageProvider* provider) noexcept
{
    _imageProvider = provider;
}

auto MarkdownRenderer::currentAlign() const noexcept -> HtmlAlign
{
    return _alignStack.empty() ? HtmlAlign::Left : _alignStack.back().align;
}

auto MarkdownRenderer::effectiveWidth() const noexcept -> int
{
    auto const total = _maxWidth > 0 ? _maxWidth : _output.columns();
    return std::max(0, total - _indent);
}

void MarkdownRenderer::writeIndent()
{
    if (_indent > 0)
        _output.writeRaw(std::string(static_cast<std::size_t>(_indent), ' '));
}

auto MarkdownRenderer::alignOffset(int contentWidth, int fieldWidth) const noexcept -> int
{
    auto const align = currentAlign();
    if (align == HtmlAlign::Left || fieldWidth <= contentWidth)
        return _indent;

    auto const slack = fieldWidth - contentWidth;
    return _indent + (align == HtmlAlign::Center ? slack / 2 : slack);
}

void MarkdownRenderer::writeAlignPadding(int contentWidth, int fieldWidth)
{
    if (auto const pad = alignOffset(contentWidth, fieldWidth); pad > 0)
        _output.writeRaw(std::string(static_cast<std::size_t>(pad), ' '));
}

void MarkdownRenderer::renderImageAltText(std::string_view alt)
{
    if (!alt.empty())
    {
        writeAlignPadding(inlineDisplayWidth(alt), effectiveWidth());
        renderInline(alt);
    }
    _output.writeRaw("\n");
}

void MarkdownRenderer::renderBlockImage(std::string_view alt,
                                        std::string_view src,
                                        std::optional<int> widthPx)
{
    if (_imageProvider == nullptr || !_imageProvider->supportsSixel())
    {
        renderImageAltText(alt);
        return;
    }

    auto const prepared = _imageProvider->prepare(src, widthPx);
    if (!prepared.has_value())
    {
        // Uniform fallback: the renderer never branches on *why* preparation failed.
        renderImageAltText(alt);
        return;
    }

    // Placement idiom shared with Screen::render(): DECSC pins the cursor to the
    // image's top-left, because terminals disagree on where it lands after a
    // sixel (DECSDM). Explicit linefeeds then advance a known number of rows.
    // The image is offset with cursor motion rather than spaces, which would
    // paint background cells some terminals composite over the sixel.
    auto const offset = alignOffset(prepared->cellWidth, effectiveWidth());

    _output.saveCursor();
    if (offset > 0)
        _output.moveRight(offset);
    _output.writeSixel(prepared->sixel);
    _output.restoreCursor();
    for ([[maybe_unused]] auto const row: std::views::iota(0, prepared->cellHeight))
        _output.linefeed();
}

void MarkdownRenderer::renderHtmlContent(std::string_view content, int headingLevel)
{
    auto const trimmed = trimAscii(content);
    if (trimmed.empty())
        return;

    // A standalone <img> or ![alt](src) becomes a block image.
    if (auto const image = detectStandaloneImage(trimmed))
    {
        renderBlockImage(image->alt, image->src, image->widthPx);
        return;
    }

    // <br> splits the content into separate aligned lines.
    auto const brPos = findCaseInsensitive(trimmed, "<br");
    if (brPos != std::string_view::npos)
    {
        auto const tag = parseHtmlTag(trimmed, brPos);
        if (tag && tag->name == "br")
        {
            renderHtmlContent(trimmed.substr(0, brPos), headingLevel);
            renderHtmlContent(trimmed.substr(tag->endPos), headingLevel);
            return;
        }
    }

    auto const markdown = translateInlineHtml(trimmed);
    if (headingLevel > 0)
    {
        renderHeading(headingLevel, markdown);
        return;
    }

    // Markdown headings are still honored inside an HTML container.
    if (auto const level = detectHeadingLevel(markdown); level > 0)
    {
        renderHeading(level, std::string_view(markdown).substr(static_cast<std::size_t>(level) + 1));
        return;
    }

    writeAlignPadding(inlineDisplayWidth(markdown), effectiveWidth());
    renderInline(markdown);
    _output.writeRaw("\n");
}

auto MarkdownRenderer::handleHtmlBlockLine(std::string_view line) -> bool
{
    auto const trimmed = trimAscii(line);
    if (trimmed.empty() || trimmed.front() != '<')
        return false;

    auto const tag = parseHtmlTag(trimmed, 0);
    if (!tag)
        return false;

    // A standalone <img> is an image, not an alignment container.
    if (tag->name == "img")
        return false;

    auto const* def = findHtmlBlockTag(tag->name);
    if (def == nullptr)
        return false;

    if (tag->isClosing)
    {
        // Pop back to (and including) the innermost frame with this tag name;
        // a stray closing tag is ignored.
        auto reversed = _alignStack | std::views::reverse;
        auto const found = std::ranges::find(reversed, tag->name, &AlignFrame::tag);
        if (found != reversed.end())
            _alignStack.erase(found.base() - 1, _alignStack.end());
        return true;
    }

    auto const align = def->alwaysCenters ? std::optional { HtmlAlign::Center }
                                          : htmlAttr(tag->attrs, "align").and_then(parseHtmlAlign);

    // A div/p/hN without an align attribute inherits the enclosing alignment.
    auto const effective = align.value_or(currentAlign());

    // Does this tag close on the same line?
    auto const closeTag = std::format("</{}>", tag->name);
    auto const closePos = findCaseInsensitive(trimmed.substr(tag->endPos), closeTag);

    if (closePos != std::string_view::npos)
    {
        auto const inner = trimmed.substr(tag->endPos, closePos);
        _alignStack.push_back({ .tag = tag->name, .align = effective });
        renderHtmlContent(inner, def->headingLevel);
        _alignStack.pop_back();

        auto const rest = trimAscii(trimmed.substr(tag->endPos + closePos + closeTag.size()));
        if (!rest.empty())
            renderLine(rest);
        return true;
    }

    // Headings must close on their own line; an unterminated one is not a container.
    if (def->headingLevel > 0)
        return false;

    _alignStack.push_back({ .tag = tag->name, .align = effective });

    auto const inner = trimAscii(trimmed.substr(tag->endPos));
    if (!inner.empty())
        renderHtmlContent(inner, 0);
    return true;
}

void MarkdownRenderer::render(std::string_view markdown)
{
    auto pos = std::size_t { 0 };
    while (pos < markdown.size())
    {
        auto const lineEnd = markdown.find('\n', pos);
        auto const line =
            (lineEnd != std::string_view::npos) ? markdown.substr(pos, lineEnd - pos) : markdown.substr(pos);

        if (_inThinkBlock)
        {
            if (line.contains("</think>"))
            {
                _inThinkBlock = false;
            }
            else
            {
                writeIndent();
                _output.writeText(line, _theme.thinkBlock);
                _output.writeRaw("\n");
            }
        }
        else if (_inCodeBlock)
        {
            auto const fence = detectCodeFence(line);
            if (!fence.empty() && fence.size() >= _codeFence.size())
            {
                _inCodeBlock = false;
                _codeFence.clear();
                _codeLanguage = LanguageId::None;
                _codeHighlightState = HighlightState::Normal;
            }
            else
            {
                writeIndent();
                if (_codeLanguage != LanguageId::None)
                {
                    auto [highlights, newState] =
                        highlightLine(line, _codeLanguage, _codeHighlightState, _highlighters);
                    _codeHighlightState = newState;
                    renderHighlightedLine(_output, line, highlights, _theme.codeBlock, currentTheme());
                }
                else
                {
                    _output.writeText(line, _theme.codeBlock);
                }
                _output.writeRaw("\n");
            }
        }
        else
        {
            // Check for think block start
            if (line.contains("<think>"))
            {
                _inThinkBlock = true;
            }
            else
            {
                auto const fence = detectCodeFence(line);
                if (!fence.empty())
                {
                    _inCodeBlock = true;
                    _codeFence = std::string(fence);
                    _codeLanguage = detectLanguageFromFenceTag(extractFenceLanguage(line), _highlighters);
                    _codeHighlightState = HighlightState::Normal;
                }
                else
                {
                    renderLine(line);
                }
            }
        }

        pos = (lineEnd != std::string_view::npos) ? lineEnd + 1 : markdown.size();
    }

    // Flush any pending table at the end of batch rendering.
    if (_inTable)
        flushTable();

    // An unterminated alignment container must not leak into the next render().
    _alignStack.clear();
}

void MarkdownRenderer::beginStream()
{
    _streaming = true;
    _streamBuffer.clear();
    _inCodeBlock = false;
    _inThinkBlock = false;
    _codeFence.clear();
    _codeLanguage = LanguageId::None;
    _codeHighlightState = HighlightState::Normal;
    _inTable = false;
    _tableLines.clear();
    _tableSeparatorSeen = false;
    _alignStack.clear();
}

void MarkdownRenderer::feedToken(std::string_view token)
{
    _streamBuffer.append(token);
    processStreamBuffer();
}

void MarkdownRenderer::endStream()
{
    // Flush any pending table before final cleanup.
    if (_inTable)
        flushTable();

    // Flush any remaining content
    if (!_streamBuffer.empty())
    {
        if (_inCodeBlock)
        {
            _output.writeText(_streamBuffer, _theme.codeBlock);
        }
        else if (_inThinkBlock)
        {
            _output.writeText(_streamBuffer, _theme.thinkBlock);
        }
        else
        {
            renderInline(_streamBuffer);
        }
        _streamBuffer.clear();
    }
    _output.writeRaw("\n");
    _output.flush();
    _streaming = false;
    _inCodeBlock = false;
    _inThinkBlock = false;
    _codeFence.clear();
}

auto MarkdownRenderer::defaultTheme() -> MarkdownTheme
{
    auto heading1 = Style {};
    heading1.bold = true;

    auto heading2 = Style {};
    heading2.bold = true;
    heading2.underline = true;

    auto heading3 = Style {};
    heading3.bold = true;

    auto headingEmphasis = Style {};
    headingEmphasis.bold = true;
    headingEmphasis.fg = 0xFFD700_rgb; // Gold — stands out against heading base style

    auto codeBlock = Style {};
    codeBlock.bg = 0x323440_rgb;

    auto codeInline = Style {};
    codeInline.bg = 0x323440_rgb;

    auto boldStyle = Style {};
    boldStyle.bold = true;

    auto italicStyle = Style {};
    italicStyle.italic = true;

    auto linkStyle = Style {};
    linkStyle.fg = 0x00B4D8_rgb;
    linkStyle.underline = true;

    auto listMarkerStyle = Style {};
    listMarkerStyle.fg = 0x00B400_rgb;

    auto blockquoteStyle = Style {};
    blockquoteStyle.italic = true;
    blockquoteStyle.dim = true;

    auto thinkBlockStyle = Style {};
    thinkBlockStyle.dim = true;

    auto tableBorderStyle = Style {};
    tableBorderStyle.dim = true;

    auto tableHeaderStyle = Style {};
    tableHeaderStyle.bold = true;

    auto tableCellStyle = Style {};

    return MarkdownTheme {
        .heading1 = heading1,
        .heading2 = heading2,
        .heading3 = heading3,
        .headingEmphasis = headingEmphasis,
        .codeBlock = codeBlock,
        .codeInline = codeInline,
        .bold = boldStyle,
        .italic = italicStyle,
        .link = linkStyle,
        .listMarker = listMarkerStyle,
        .blockquote = blockquoteStyle,
        .thinkBlock = thinkBlockStyle,
        .tableBorder = tableBorderStyle,
        .tableHeader = tableHeaderStyle,
        .tableCell = tableCellStyle,
    };
}

void MarkdownRenderer::renderLine(std::string_view line)
{
    // GitHub-style HTML alignment containers (<div align>, <p align>, <center>, <hN align>).
    if (handleHtmlBlockLine(line))
        return;

    // Table row detection (must come before other block-level checks)
    if (handleTableLine(line))
        return;

    // Empty line
    if (line.empty())
    {
        _output.writeRaw("\n");
        return;
    }

    // A line consisting solely of an image is placed as a block (Sixel or alt text).
    if (auto const image = detectStandaloneImage(line))
    {
        renderBlockImage(image->alt, image->src, image->widthPx);
        return;
    }

    // Heading
    auto const headingLevel = detectHeadingLevel(line);
    if (headingLevel > 0)
    {
        auto const text = line.substr(static_cast<std::size_t>(headingLevel) + 1);
        renderHeading(headingLevel, text);
        return;
    }

    // Blockquote
    auto const bqLen = detectBlockquote(line);
    if (bqLen > 0)
    {
        writeIndent();
        _output.writeText("│ ", _theme.blockquote);
        renderInline(line.substr(bqLen));
        _output.writeRaw("\n");
        return;
    }

    // List item
    auto const listLen = detectListMarker(line);
    if (listLen > 0)
    {
        writeIndent();
        auto const markerEnd = line.find(' ', 0);
        if (markerEnd != std::string_view::npos && markerEnd < listLen)
        {
            _output.writeText(line.substr(0, markerEnd + 1), _theme.listMarker);
            renderInline(line.substr(listLen));
        }
        else
        {
            renderInline(line);
        }
        _output.writeRaw("\n");
        return;
    }

    // Regular paragraph line
    writeAlignPadding(inlineDisplayWidth(line), effectiveWidth());
    renderInline(line);
    _output.writeRaw("\n");
}

namespace
{
    /// @brief The styles one inline run renders with.
    ///
    /// The emphasis, code and link styles are the theme's, underlined when the base style is, so
    /// that a heading's or a link's underline is not interrupted by the inline markup inside it.
    struct InlineStyles
    {
        Style const* base;         ///< Style for plain text, or nullptr for unstyled raw output.
        Style const* boldOverride; ///< The caller's style for bold text, or nullptr for the theme's.
        Style bold;                ///< `**bold**` and `__bold__`.
        Style italic;              ///< `*italic*`.
        Style code;                ///< `` `code` ``.
        Style link;                ///< Links, autolinks, and the label of an HTML anchor.
    };

    /// @brief An emphasis delimiter and the style of the text it encloses.
    struct EmphasisRule
    {
        std::string_view delimiter;  ///< Opens and closes the span.
        Style InlineStyles::* style; ///< Style of the enclosed text.
    };

    /// @brief The emphasis delimiters, in the order they are tried: `**` before `*`, so that an
    ///        unclosed `**` still reaches the italic rule.
    constexpr auto EmphasisRules = std::array {
        EmphasisRule { "**", &InlineStyles::bold },
        EmphasisRule { "*", &InlineStyles::italic },
        EmphasisRule { "__", &InlineStyles::bold },
    };

    /// @brief The characters that may start an inline construct; plain text runs up to the next one.
    constexpr auto InlineSpecialCharacters = std::string_view { "`*_[!<" };

    /// @brief The closing tag of an inline HTML anchor.
    constexpr auto AnchorCloseTag = std::string_view { "</a>" };

    /// @brief Renders inline markdown: code spans, emphasis, links, autolinks, inline HTML anchors
    ///        and images, and the plain text between them.
    ///
    /// Each construct is one rule of a table, tried in order at a character that may start it; the
    /// first that matches renders its span, and text no rule matches is written as plain text.
    class InlineRenderer
    {
      public:
        /// @brief Constructs a renderer writing to @p output in the styles of @p theme.
        /// @param output The terminal output to write to; must outlive the renderer.
        /// @param theme The styling theme; must outlive the renderer.
        InlineRenderer(TerminalOutput& output, MarkdownTheme const& theme) noexcept:
            _output(output), _theme(theme)
        {
        }

        /// @brief Renders @p text.
        /// @param text The inline markdown to render.
        /// @param baseStyle Style for plain text (nullptr = unstyled raw output).
        /// @param boldStyle Style override for bold text (nullptr = the theme's).
        void render(std::string_view text, Style const* baseStyle, Style const* boldStyle)
        {
            auto const run = Run { .text = text, .styles = stylesFor(baseStyle, boldStyle) };
            auto pos = std::size_t { 0 };
            while (pos < text.size())
                pos = renderAt(run, pos);
        }

      private:
        /// @brief The text being rendered and the styles it renders with.
        struct Run
        {
            std::string_view text; ///< The inline markdown.
            InlineStyles styles;   ///< Its styles.
        };

        /// @brief Renders the construct at a position, if it is one.
        /// @return The position after the construct, or std::nullopt when it does not match.
        using RuleFn = auto (InlineRenderer::*)(Run const&, std::size_t) -> std::optional<std::size_t>;

        /// @brief An inline construct: the characters that may start it, and how it renders.
        struct Rule
        {
            std::string_view triggers; ///< Characters that may start the construct.
            RuleFn render;             ///< Renders it.
        };

        /// @brief The styles a run renders with, given the caller's base and bold styles.
        [[nodiscard]] auto stylesFor(Style const* baseStyle, Style const* boldStyle) const -> InlineStyles
        {
            auto styles = InlineStyles {
                .base = baseStyle,
                .boldOverride = boldStyle,
                .bold = boldStyle ? *boldStyle : _theme.bold,
                .italic = _theme.italic,
                .code = _theme.codeInline,
                .link = _theme.link,
            };
            if (baseStyle && baseStyle->underline)
                for (auto* const style:
                     std::array { &styles.bold, &styles.italic, &styles.code, &styles.link })
                    style->underline = true;
            return styles;
        }

        /// @brief Renders the construct or the plain text starting at @p pos.
        /// @return The position after what was rendered.
        auto renderAt(Run const& run, std::size_t pos) -> std::size_t
        {
            // The inline constructs, in the order they are tried at one position.
            static constexpr auto Rules = std::array {
                Rule { .triggers = "`", .render = &InlineRenderer::renderCodeSpan },
                Rule { .triggers = "*_", .render = &InlineRenderer::renderEmphasis },
                Rule { .triggers = "<", .render = &InlineRenderer::renderHtmlTag },
                Rule { .triggers = "<", .render = &InlineRenderer::renderAutolink },
                Rule { .triggers = "[!", .render = &InlineRenderer::renderLinkSpan },
            };
            for (auto const& rule: Rules)
            {
                if (!rule.triggers.contains(run.text[pos]))
                    continue;
                if (auto const next = (this->*rule.render)(run, pos))
                    return *next;
            }
            return renderPlainText(run, pos);
        }

        /// @brief Inline code: `` `...` `` or ``` ``...`` ``` (CommonMark multi-backtick).
        auto renderCodeSpan(Run const& run, std::size_t pos) -> std::optional<std::size_t>
        {
            auto const span = findInlineCodeEnd(run.text, pos);
            if (!span)
                return std::nullopt;
            _output.writeText(span->content, run.styles.code);
            return span->endPos;
        }

        /// @brief Bold and italic, by the first rule of EmphasisRules whose delimiter is closed.
        auto renderEmphasis(Run const& run, std::size_t pos) -> std::optional<std::size_t>
        {
            for (auto const& [delimiter, style]: EmphasisRules)
            {
                if (!run.text.substr(pos).starts_with(delimiter))
                    continue;
                auto const contentStart = pos + delimiter.size();
                auto const close = run.text.find(delimiter, contentStart);
                if (close == std::string_view::npos)
                    continue;
                _output.writeText(run.text.substr(contentStart, close - contentStart), run.styles.*style);
                return close + delimiter.size();
            }
            return std::nullopt;
        }

        /// @brief Inline HTML: an `<a href>` anchor, or an `<img>` that degrades to its alt text.
        ///
        /// Block placement of an image happens in renderLine()/renderHtmlContent().
        auto renderHtmlTag(Run const& run, std::size_t pos) -> std::optional<std::size_t>
        {
            auto const tag = parseHtmlTag(run.text, pos);
            if (!tag || tag->isClosing)
                return std::nullopt;
            if (tag->name == "a")
                return renderHtmlAnchor(run, *tag);
            if (tag->name == "img")
            {
                _output.writeText(htmlAttr(tag->attrs, "alt").value_or(std::string_view {}), plainStyle(run));
                return tag->endPos;
            }
            return std::nullopt;
        }

        /// @brief An `<a href="...">label</a>` anchor whose opening @p tag has been parsed.
        auto renderHtmlAnchor(Run const& run, HtmlTag const& tag) -> std::optional<std::size_t>
        {
            auto const href = htmlAttr(tag.attrs, "href");
            auto const rest = run.text.substr(tag.endPos);
            auto const close = findCaseInsensitive(rest, AnchorCloseTag);
            if (!href || close == std::string_view::npos)
                return std::nullopt;
            renderLinkLabel(run, rest.substr(0, close), *href);
            return tag.endPos + close + AnchorCloseTag.size();
        }

        /// @brief A CommonMark autolink: `<https://example.com>` or `<user@example.com>`.
        ///
        /// The no-whitespace/no-quote rule of isAutolinkTarget() keeps HTML tags out of it.
        auto renderAutolink(Run const& run, std::size_t pos) -> std::optional<std::size_t>
        {
            auto const close = run.text.find('>', pos + 1);
            if (close == std::string_view::npos)
                return std::nullopt;
            auto const inner = run.text.substr(pos + 1, close - pos - 1);
            if (!isAutolinkTarget(inner))
                return std::nullopt;
            auto const url = isAbsoluteUrl(inner) ? std::string(inner) : std::format("mailto:{}", inner);
            _output.writeHyperlink(inner, url, run.styles.link);
            return close + 1;
        }

        /// @brief A link `[text](url)`, or an image `![alt](src)` that degrades to its alt text.
        ///
        /// An image sharing a line with other content is its alt text; block placement happens in
        /// renderLine()/renderHtmlContent().
        auto renderLinkSpan(Run const& run, std::size_t pos) -> std::optional<std::size_t>
        {
            auto const span = findLinkSpan(run.text, pos);
            if (!span)
                return std::nullopt;
            if (span->isImage)
                _output.writeText(span->label, plainStyle(run));
            else
                renderLinkLabel(run, span->label, span->url);
            return span->endPos;
        }

        /// @brief Renders a link's label as inline markdown, hyperlinked when @p url is absolute.
        ///
        /// Relative paths and fragments would be broken links in a terminal, so they are not
        /// clickable. Recursing over the label renders the README badge idiom
        /// `[![alt](badge.svg)](target)` as its alt text, hyperlinked.
        void renderLinkLabel(Run const& run, std::string_view label, std::string_view url)
        {
            auto const clickable = isAbsoluteUrl(url);
            if (clickable)
                _output.beginHyperlink(url, {});
            render(label, &run.styles.link, run.styles.boldOverride);
            if (clickable)
                _output.endHyperlink();
        }

        /// @brief Plain text from @p pos up to the next character that may start a construct.
        /// @return The position after the text.
        auto renderPlainText(Run const& run, std::size_t pos) -> std::size_t
        {
            auto const end =
                std::min(run.text.find_first_of(InlineSpecialCharacters, pos + 1), run.text.size());
            auto const span = run.text.substr(pos, end - pos);
            if (run.styles.base)
                _output.writeText(span, *run.styles.base);
            else
                _output.writeRaw(span);
            return end;
        }

        /// @brief The style of text that degrades to plain text, such as an image's alt text.
        [[nodiscard]] static auto plainStyle(Run const& run) -> Style
        {
            return run.styles.base ? *run.styles.base : Style {};
        }

        TerminalOutput& _output;
        MarkdownTheme const& _theme;
    };

    /// @brief Row index a cell-style callback receives for a table's header row.
    constexpr auto HeaderRowIndex = std::numeric_limits<std::size_t>::max();

    /// @brief Whether a compact table emphasizes its header row and underlines it.
    enum class CompactHeader : std::uint8_t
    {
        Plain,      ///< The header renders like a data row, with no underline.
        Emphasized, ///< The header renders in the header style, underlined.
    };

    /// @brief Whether table cells word-wrap to their column width.
    enum class CellWrapping : std::uint8_t
    {
        Off, ///< Each row is one physical line.
        On,  ///< A cell wider than its column wraps onto further physical lines.
    };

    /// @brief The space either side of a cell's content.
    struct CellPadding
    {
        int left = 0;  ///< Columns before the content.
        int right = 0; ///< Columns after the content.
    };

    /// @brief How @p alignment distributes @p padding columns around a cell's content.
    [[nodiscard]] auto splitPadding(TableAlignment alignment, int padding) noexcept -> CellPadding
    {
        switch (alignment)
        {
            case TableAlignment::Left: return { .left = 0, .right = padding };
            case TableAlignment::Right: return { .left = padding, .right = 0 };
            case TableAlignment::Center: return { .left = padding / 2, .right = padding - (padding / 2) };
        }
        return { .left = 0, .right = padding };
    }

    /// @brief A cell's text as it fits its column, and its display width.
    struct FittedCell
    {
        std::string text; ///< The text, truncated with an ellipsis if it was wider than the column.
        int width;        ///< Its display width.
    };

    /// @brief Fits @p rawText into @p columnWidth, truncating as a last-resort guard.
    [[nodiscard]] auto fitCellText(std::string_view rawText, int columnWidth) -> FittedCell
    {
        auto const renderedWidth = inlineDisplayWidth(rawText);
        if (renderedWidth <= columnWidth)
            return { .text = std::string(rawText), .width = renderedWidth };
        auto text = truncateToDisplayWidth(rawText, columnWidth);
        auto const width = inlineDisplayWidth(text);
        return { .text = std::move(text), .width = width };
    }

    /// @brief The text of cell @p column of a row, or empty when the row is shorter.
    [[nodiscard]] auto cellAt(std::span<std::string const> cells, std::size_t column) -> std::string_view
    {
        return column < cells.size() ? std::string_view { cells[column] } : std::string_view {};
    }

    /// @brief The alignment of @p column, Left when the separator row did not give one.
    [[nodiscard]] auto alignmentOf(ParsedTable const& table, std::size_t column) -> TableAlignment
    {
        return column < table.alignments.size() ? table.alignments[column] : TableAlignment::Left;
    }

    /// @brief A run of @p count spaces.
    [[nodiscard]] auto spaces(int count) -> std::string
    {
        // Not `return { count, ' ' }`: braces would pick std::string's initializer-list constructor.
        auto run = std::string {};
        run.resize(static_cast<std::size_t>(count), ' ');
        return run;
    }

    /// @brief Shrinks the last of a compact table's columns so the table fits @p availableWidth.
    ///
    /// Only the last column gives way, and never below three columns; the others keep their width.
    /// A compact table's overhead is its two-column indent and a two-column gap between columns.
    /// @param widths The column widths, one per column; the last is modified in place.
    /// @param availableWidth The width the table may take.
    void shrinkLastColumnToFit(std::span<int> widths, int availableWidth)
    {
        if (widths.size() < 2)
            return;
        auto const overhead = 2 + (2 * (static_cast<int>(widths.size()) - 1));
        auto const fixedTotal = std::accumulate(widths.begin(), std::prev(widths.end()), 0);
        auto const available = availableWidth - overhead - fixedTotal;
        if (available >= 3 && available < widths.back())
            widths.back() = available;
    }

    /// @brief Word-wraps each cell of a row to its column's width.
    /// @param cells The row's cells; a missing trailing cell is empty.
    /// @param widths The column widths, one per column.
    /// @return The row's physical lines, at least one, each with one text per column.
    [[nodiscard]] auto wrapRow(std::span<std::string const> cells, std::span<int const> widths)
        -> std::vector<std::vector<std::string>>
    {
        auto wrappedCells = std::vector<std::vector<std::string>> {};
        wrappedCells.reserve(widths.size());
        auto lineCount = std::size_t { 1 };
        for (auto const column: std::views::iota(std::size_t { 0 }, widths.size()))
        {
            wrappedCells.push_back(wrapText(cellAt(cells, column), widths[column]));
            lineCount = std::max(lineCount, wrappedCells.back().size());
        }

        auto lines =
            std::vector<std::vector<std::string>>(lineCount, std::vector<std::string>(widths.size()));
        for (auto const column: std::views::iota(std::size_t { 0 }, wrappedCells.size()))
            for (auto const line: std::views::iota(std::size_t { 0 }, wrappedCells[column].size()))
                lines[line][column] = std::move(wrappedCells[column][line]);
        return lines;
    }

    /// @brief What a compact table renders with besides the table: the output and its styling.
    struct CompactTableContext
    {
        TerminalOutput& output;       ///< Where the table is written.
        MarkdownTheme const& theme;   ///< Header, cell and border styles.
        CellStyleFn const& cellStyle; ///< Per-cell style override, or empty.
        int indent;                   ///< Left margin of every line, in cells.
        CellWrapping wrapping;        ///< Whether cells wrap to their column width.
    };

    /// @brief Renders a table in the compact layout: an indented header, optionally emphasized and
    ///        underlined, then the rows, with columns separated by a gap and no borders.
    class CompactTableWriter
    {
      public:
        /// @brief Constructs a writer for @p table with the given column widths.
        /// @param context The output and styling; its references must outlive the writer.
        /// @param table The table; must outlive the writer.
        /// @param widths The column widths, one per column.
        CompactTableWriter(CompactTableContext context, ParsedTable const& table, std::vector<int> widths):
            _context(context), _table(table), _widths(std::move(widths))
        {
        }

        /// @brief Renders the table.
        /// @param header Whether the header is emphasized and underlined.
        void render(CompactHeader header)
        {
            if (!_table.headers.empty())
            {
                auto const& headerStyle = header == CompactHeader::Emphasized ? _context.theme.tableHeader
                                                                              : _context.theme.tableCell;
                renderRow(_table.headers, headerStyle, HeaderRowIndex);
            }
            if (header == CompactHeader::Emphasized)
                renderUnderline();
            for (auto const rowIndex: std::views::iota(std::size_t { 0 }, _table.rows.size()))
                renderRow(_table.rows[rowIndex], _context.theme.tableCell, rowIndex);
        }

      private:
        /// @brief The indent before every line and between the columns of a row.
        static constexpr auto Gap = std::string_view { "  " };

        /// @brief Renders one row, as several physical lines when its cells wrap.
        void renderRow(std::span<std::string const> cells, Style const& rowStyle, std::size_t rowIndex)
        {
            if (_context.wrapping == CellWrapping::Off)
            {
                renderLine(cells, rowStyle, rowIndex);
                return;
            }
            for (auto const& line: wrapRow(cells, _widths))
                renderLine(line, rowStyle, rowIndex);
        }

        /// @brief Renders one physical line of a row.
        void renderLine(std::span<std::string const> cells, Style const& rowStyle, std::size_t rowIndex)
        {
            writeLineStart();
            for (auto const column: std::views::iota(std::size_t { 0 }, _table.columnCount))
            {
                if (column > 0)
                    _context.output.writeRaw(Gap);
                renderCell(cellAt(cells, column), column, rowStyle, rowIndex);
            }
            _context.output.writeRaw("\n");
        }

        /// @brief Renders one cell, aligned within its column, in the callback's style if it gives
        ///        one and in @p rowStyle otherwise.
        void renderCell(std::string_view rawText,
                        std::size_t column,
                        Style const& rowStyle,
                        std::size_t rowIndex)
        {
            auto const fitted = fitCellText(rawText, _widths[column]);
            auto const padding =
                splitPadding(alignmentOf(_table, column), std::max(0, _widths[column] - fitted.width));
            _context.output.writeRaw(spaces(padding.left));
            auto const customStyle =
                _context.cellStyle ? _context.cellStyle(rowIndex, column, rawText) : std::nullopt;
            InlineRenderer { _context.output, _context.theme }.render(
                fitted.text, customStyle ? &*customStyle : &rowStyle, nullptr);
            _context.output.writeRaw(spaces(padding.right));
        }

        /// @brief Renders the dashes under the header, one run per column.
        void renderUnderline()
        {
            writeLineStart();
            for (auto const column: std::views::iota(std::size_t { 0 }, _table.columnCount))
            {
                if (column > 0)
                    _context.output.writeRaw(Gap);
                _context.output.writeText(std::string(static_cast<std::size_t>(_widths[column]), '-'),
                                          _context.theme.tableBorder);
            }
            _context.output.writeRaw("\n");
        }

        /// @brief Writes the renderer's indent, if any, and the table's own.
        void writeLineStart()
        {
            if (_context.indent > 0)
                _context.output.writeRaw(spaces(_context.indent));
            _context.output.writeRaw(Gap);
        }

        CompactTableContext _context;
        ParsedTable const& _table;
        std::vector<int> _widths;
    };

} // namespace

void MarkdownRenderer::renderInline(std::string_view text, Style const* baseStyle, Style const* boldStyle)
{
    InlineRenderer { _output, _theme }.render(text, baseStyle, boldStyle);
}

void MarkdownRenderer::processStreamBuffer()
{
    // Process complete lines from the stream buffer
    while (true)
    {
        auto const newlinePos = _streamBuffer.find('\n');
        if (newlinePos == std::string::npos)
            break;

        auto const line = std::string_view(_streamBuffer).substr(0, newlinePos);

        if (_inThinkBlock)
        {
            if (line.contains("</think>"))
            {
                _inThinkBlock = false;
            }
            else
            {
                writeIndent();
                _output.writeText(line, _theme.thinkBlock);
                _output.writeRaw("\n");
            }
        }
        else if (_inCodeBlock)
        {
            auto const fence = detectCodeFence(line);
            if (!fence.empty() && fence.size() >= _codeFence.size())
            {
                _inCodeBlock = false;
                _codeFence.clear();
                _codeLanguage = LanguageId::None;
                _codeHighlightState = HighlightState::Normal;
            }
            else
            {
                writeIndent();
                if (_codeLanguage != LanguageId::None)
                {
                    auto [highlights, newState] =
                        highlightLine(line, _codeLanguage, _codeHighlightState, _highlighters);
                    _codeHighlightState = newState;
                    renderHighlightedLine(_output, line, highlights, _theme.codeBlock, currentTheme());
                }
                else
                {
                    _output.writeText(line, _theme.codeBlock);
                }
                _output.writeRaw("\n");
            }
        }
        else
        {
            if (line.contains("<think>"))
            {
                _inThinkBlock = true;
            }
            else
            {
                auto const fence = detectCodeFence(line);
                if (!fence.empty())
                {
                    _inCodeBlock = true;
                    _codeFence = std::string(fence);
                    _codeLanguage = detectLanguageFromFenceTag(extractFenceLanguage(line), _highlighters);
                    _codeHighlightState = HighlightState::Normal;
                }
                else
                {
                    renderLine(line);
                }
            }
        }

        _streamBuffer.erase(0, newlinePos + 1);
        _output.flush();
    }
}

auto MarkdownRenderer::handleTableLine(std::string_view line) -> bool
{
    if (_inTable)
    {
        if (detectTableRow(line))
        {
            _tableLines.emplace_back(line);
            if (detectTableSeparator(line))
                _tableSeparatorSeen = true;
            return true;
        }
        // Line is not a table row — flush the table, let caller render this line normally.
        flushTable();
        return false;
    }

    // Not currently in a table — check if this line starts one.
    if (detectTableRow(line))
    {
        _inTable = true;
        _tableLines.clear();
        _tableSeparatorSeen = false;
        _tableLines.emplace_back(line);
        if (detectTableSeparator(line))
            _tableSeparatorSeen = true;
        return true;
    }

    return false;
}

void MarkdownRenderer::flushTable()
{
    _inTable = false;

    if (!_tableSeparatorSeen)
    {
        // Not a valid table — render buffered lines as plain paragraphs.
        for (auto const& bufferedLine: _tableLines)
        {
            renderInline(bufferedLine);
            _output.writeRaw("\n");
        }
        _tableLines.clear();
        _tableSeparatorSeen = false;
        return;
    }

    // Parse into a ParsedTable.
    auto table = ParsedTable {};

    // Find the separator row index (should be index 1 for a valid GFM table).
    auto separatorIdx = std::size_t { 0 };
    for (auto const i: std::views::iota(std::size_t { 0 }, _tableLines.size()))
    {
        if (detectTableSeparator(_tableLines[i]))
        {
            separatorIdx = i;
            break;
        }
    }

    // Header is the row before the separator.
    if (separatorIdx > 0)
        table.headers = splitTableRow(_tableLines[separatorIdx - 1]);

    table.alignments = parseTableAlignments(_tableLines[separatorIdx]);
    table.columnCount = table.headers.size();

    // Data rows come after the separator.
    for (auto const i: std::views::iota(separatorIdx + 1, std::max(separatorIdx + 1, _tableLines.size())))
    {
        auto cells = splitTableRow(_tableLines[i]);
        // Pad or truncate to match column count.
        cells.resize(table.columnCount);
        table.rows.push_back(std::move(cells));
    }

    // Ensure alignments match column count.
    table.alignments.resize(table.columnCount, TableAlignment::Left);

    renderTable(table);

    _tableLines.clear();
    _tableSeparatorSeen = false;
}

void MarkdownRenderer::renderTable(ParsedTable const& table)
{
    if (_tableRenderStyle == TableRenderStyle::Compact)
    {
        renderTableCompact(table, /*showHeader=*/true);
        return;
    }
    if (_tableRenderStyle == TableRenderStyle::Plain)
    {
        renderTableCompact(table, /*showHeader=*/false);
        return;
    }

    auto widths = computeColumnWidths(table);
    auto const border = BorderChars::fromStyle(BorderStyle::Rounded);

    // Constrain widths to the width available beside the indent.
    if (_maxWidth > 0)
        constrainColumnWidths(widths, effectiveWidth());

    // Helper to render a horizontal border line.
    auto renderHLine = [&](std::string_view left, std::string_view mid, std::string_view right) {
        writeIndent();
        _output.writeText(left, _theme.tableBorder);
        for (auto const col: std::views::iota(std::size_t { 0 }, table.columnCount))
        {
            // width + 2 for padding spaces around cell content
            for ([[maybe_unused]] auto const i: std::views::iota(0, std::max(0, widths[col] + 2)))
                _output.writeText(border.horizontal, _theme.tableBorder);
            if (col + 1 < table.columnCount)
                _output.writeText(mid, _theme.tableBorder);
        }
        _output.writeText(right, _theme.tableBorder);
        _output.writeRaw("\n");
    };

    // Helper to render a single physical line of cells.
    auto renderCellLine = [&](std::vector<std::string> const& cellTexts,
                              std::vector<int> const& colWidths,
                              Style const& cellStyle) {
        writeIndent();
        _output.writeText(border.vertical, _theme.tableBorder);
        for (auto const col: std::views::iota(std::size_t { 0 }, table.columnCount))
        {
            auto const& rawText = (col < cellTexts.size()) ? cellTexts[col] : std::string {};
            auto const alignment =
                (col < table.alignments.size()) ? table.alignments[col] : TableAlignment::Left;
            auto const renderedWidth = inlineDisplayWidth(rawText);

            // Truncate as last-resort guard if text still overflows column width.
            auto const text =
                (renderedWidth > colWidths[col]) ? truncateToDisplayWidth(rawText, colWidths[col]) : rawText;
            auto const finalWidth =
                (renderedWidth > colWidths[col]) ? inlineDisplayWidth(text) : renderedWidth;
            auto const padding = std::max(0, colWidths[col] - finalWidth);

            auto leftPad = 0;
            auto rightPad = 0;
            switch (alignment)
            {
                case TableAlignment::Left: rightPad = padding; break;
                case TableAlignment::Right: leftPad = padding; break;
                case TableAlignment::Center:
                    leftPad = padding / 2;
                    rightPad = padding - leftPad;
                    break;
            }

            _output.writeRaw(" ");
            _output.writeRaw(std::string(static_cast<std::size_t>(leftPad), ' '));
            renderInline(text, &cellStyle);
            _output.writeRaw(std::string(static_cast<std::size_t>(rightPad), ' '));
            _output.writeRaw(" ");
            _output.writeText(border.vertical, _theme.tableBorder);
        }
        _output.writeRaw("\n");
    };

    // Helper to render a row with word wrapping when maxWidth is active.
    auto renderRow = [&](std::vector<std::string> const& cells, Style const& cellStyle) {
        if (_maxWidth <= 0)
        {
            // No wrapping — single-line row.
            renderCellLine(cells, widths, cellStyle);
            return;
        }

        // Wrap each cell and find the maximum number of physical lines.
        auto wrappedCells = std::vector<std::vector<std::string>> {};
        wrappedCells.reserve(table.columnCount);
        auto maxLines = std::size_t { 1 };

        for (auto const col: std::views::iota(std::size_t { 0 }, table.columnCount))
        {
            auto const& text = (col < cells.size()) ? cells[col] : std::string {};
            auto wrapped = wrapText(text, widths[col]);
            maxLines = std::max(maxLines, wrapped.size());
            wrappedCells.push_back(std::move(wrapped));
        }

        // Render each physical line.
        for (auto const line: std::views::iota(std::size_t { 0 }, maxLines))
        {
            auto lineTexts = std::vector<std::string>(table.columnCount);
            for (auto const col: std::views::iota(std::size_t { 0 }, table.columnCount))
            {
                if (col < wrappedCells.size() && line < wrappedCells[col].size())
                    lineTexts[col] = wrappedCells[col][line];
            }
            renderCellLine(lineTexts, widths, cellStyle);
        }
    };

    // Top border
    renderHLine(border.topLeft, border.topT, border.topRight);

    // Header row
    renderRow(table.headers, _theme.tableHeader);

    // Separator between header and data
    renderHLine(border.leftT, border.cross, border.rightT);

    // Data rows
    for (auto const& row: table.rows)
        renderRow(row, _theme.tableCell);

    // Bottom border
    renderHLine(border.bottomLeft, border.bottomT, border.bottomRight);
}

void MarkdownRenderer::renderTableCompact(ParsedTable const& table, bool showHeader)
{
    auto widths = computeColumnWidths(table);
    if (_maxWidth > 0)
        shrinkLastColumnToFit(widths, effectiveWidth());

    auto const context = CompactTableContext {
        .output = _output,
        .theme = _theme,
        .cellStyle = _cellStyleFn,
        .indent = _indent,
        .wrapping = _maxWidth > 0 ? CellWrapping::On : CellWrapping::Off,
    };
    CompactTableWriter { context, table, std::move(widths) }.render(showHeader ? CompactHeader::Emphasized
                                                                               : CompactHeader::Plain);
}

void MarkdownRenderer::renderHeading(int level, std::string_view text)
{
    auto const& headingStyle = [&]() -> Style const& {
        switch (level)
        {
            case 1: return _theme.heading1;
            case 2: return _theme.heading2;
            default: return _theme.heading3;
        }
    }();

    auto const contentWidth = inlineDisplayWidth(text);

    // Under DEC line attributes every cell — including the indent and padding
    // spaces, which are emitted after the attribute — is drawn two columns wide.
    // The line therefore holds only half as many cells, and the indent costs two
    // columns rather than one.
    auto const doubleWide = _fullWidthMode && level <= 2;
    auto const totalCells = _maxWidth > 0 ? _maxWidth : _output.columns();
    auto const lineCells = doubleWide ? totalCells / 2 : totalCells;
    auto const fieldWidth = std::max(0, lineCells - _indent);

    auto const renderPaddedText = [&] {
        writeAlignPadding(contentWidth, fieldWidth);
        renderInline(text, &headingStyle, &_theme.headingEmphasis);
        _output.writeRaw("\n");
    };

    if (_fullWidthMode && level == 1)
    {
        // Double-height + double-width: top half, then bottom half (same text on both lines)
        _output.setDoubleHeightTop();
        renderPaddedText();
        _output.setDoubleHeightBottom();
        renderPaddedText();
        _output.setSingleWidth();
    }
    else if (_fullWidthMode && level == 2)
    {
        // Double-width only: single line
        _output.setDoubleWidth();
        renderPaddedText();
        _output.setSingleWidth();
    }
    else
    {
        renderPaddedText();
    }
}

} // namespace core::tui

// SPDX-License-Identifier: Apache-2.0
#include <core/tui/CompletionPopup.hpp>

#include <core/tui/Box.hpp>
#include <core/tui/Canvas.hpp>
#include <core/tui/PopupKeyDispatch.hpp>
#include <core/tui/Theme.hpp>
#include <core/tui/Unicode.hpp>

#include <libunicode/utf8_grapheme_segmenter.h>

#include <algorithm>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core::tui
{

CompletionPopup::CompletionPopup(BorderStyle border): _border(border)
{
}

namespace
{
    constexpr int DetailMaxWidth = 40; ///< Maximum detail panel width.
    constexpr int DetailMinWidth = 20; ///< Minimum detail panel width.

    /// @brief Truncates a string to fit within a given width, adding ellipsis.
    /// @return A pair of (truncated string, display width).
    auto truncateWithEllipsis(std::string_view text, int maxWidth) -> std::pair<std::string, int>
    {
        std::string result;
        int cols = 0;
        auto segmenter = unicode::utf8_grapheme_segmenter(text);

        auto next = segmenter.begin();
        while (next != segmenter.end())
        {
            auto it = next;
            ++next;

            auto const& cluster = *it;

            // Calculate cluster width
            int const clusterWidth = graphemeClusterWidth(cluster);

            // Check if adding this cluster plus "..." would exceed max
            if (cols + clusterWidth + 3 > maxWidth)
                break;

            // Get the cluster as string_view
            char const* clusterStart = it._clusterStart;
            char const* clusterEnd =
                (next != segmenter.end()) ? next._clusterStart : (text.data() + text.size());
            result.append(clusterStart, clusterEnd);
            cols += clusterWidth;
        }

        result += "...";
        return { result, cols + 3 };
    }

    /// @brief truncateWithEllipsis() with a description's ellipsis: one column (U+2026), not three dots.
    /// @return A pair of (truncated string, display width).
    auto truncateDescription(std::string_view text, int maxWidth) -> std::pair<std::string, int>
    {
        auto [truncated, width] = truncateWithEllipsis(text, maxWidth);
        if (truncated.ends_with("..."))
        {
            truncated.erase(truncated.size() - 3);
            truncated += "\u2026";
            width -= 2; // Ellipsis is 1 column instead of 3
        }
        return { std::move(truncated), width };
    }

    /// @brief Writes an item's text at column 1 of @p row, its fuzzy-matched graphemes highlighted.
    /// @param canvas The canvas to draw on.
    /// @param row The row to draw on.
    /// @param text The text to write.
    /// @param style The item's style.
    /// @param matchPositions Grapheme indices to highlight; none writes the text plainly.
    void putItemText(Canvas& canvas,
                     int row,
                     std::string_view text,
                     Style const& style,
                     std::vector<size_t> const& matchPositions)
    {
        if (matchPositions.empty())
            canvas.putString(row, 1, text, style);
        else
            putStringWithHighlights(
                canvas, row, 1, text, style, canvas.theme().completionMatch, matchPositions);
    }

    /// @brief Writes an item's text into a row too narrow for the text and its description: the text
    /// keeps room for up to 10 columns of description, and is cut with an ellipsis past that.
    /// @param canvas The canvas to draw on.
    /// @param row The row to draw on.
    /// @param innerWidth The row's width inside the border.
    /// @param item The item whose text to write.
    /// @param descWidth The display width of the item's description, 0 when it has none.
    /// @param style The item's style.
    /// @return The display width the text took.
    int putNarrowItemText(Canvas& canvas,
                          int row,
                          int innerWidth,
                          completer::CompletionItem const& item,
                          int descWidth,
                          Style const& style)
    {
        std::string_view const text = item.displayText.empty() ? item.text : item.displayText;
        int maxTextWidth = innerWidth - (descWidth > 0 ? 2 + std::min(10, descWidth) : 0);
        if (maxTextWidth < 5)
            maxTextWidth = innerWidth;

        int const textWidth = stringWidth(text);
        if (textWidth <= maxTextWidth)
        {
            putItemText(canvas, row, text, style, item.matchPositions);
            return textWidth;
        }

        // Highlighting is dropped on truncated text, whose match positions may no longer be valid.
        auto const [truncated, truncatedWidth] = truncateWithEllipsis(text, maxTextWidth);
        canvas.putString(row, 1, truncated, style);
        return truncatedWidth;
    }

    /// @brief Writes a description right-aligned in what @p remaining columns the text left of the row,
    /// cut with an ellipsis when it does not fit, and not at all when 5 columns or fewer are left.
    /// @param canvas The canvas to draw on.
    /// @param row The row to draw on.
    /// @param innerWidth The row's width inside the border.
    /// @param remaining The columns the item's text left free.
    /// @param desc The description.
    /// @param descWidth The description's display width; nothing is written when it is 0.
    void putNarrowDescription(
        Canvas& canvas, int row, int innerWidth, int remaining, std::string_view desc, int descWidth)
    {
        if (descWidth <= 0 || remaining <= 5)
            return;

        auto const& style = canvas.theme().completionDesc;
        int const availableDesc = remaining - 2;
        if (descWidth <= availableDesc)
        {
            canvas.putString(row, 1 + innerWidth - descWidth, desc, style);
            return;
        }

        auto const [truncated, truncatedWidth] = truncateDescription(desc, availableDesc - 1);
        canvas.putString(row, 1 + innerWidth - truncatedWidth, truncated, style);
    }

    /// @brief Draws one completion item's row inside the popup's border: the text on the left, the
    /// description right-aligned, each shortened when both do not fit.
    /// @param canvas The canvas to draw on.
    /// @param row The row to draw on.
    /// @param innerWidth The row's width inside the border.
    /// @param item The item to draw.
    /// @param style The item's style: the selected or the normal item style.
    void renderItemRow(
        Canvas& canvas, int row, int innerWidth, completer::CompletionItem const& item, Style const& style)
    {
        std::string_view const text = item.displayText.empty() ? item.text : item.displayText;
        std::string_view const desc = item.description;
        int const descWidth = desc.empty() ? 0 : stringWidth(desc);

        canvas.fill(Rect { .x = 1, .y = row, .width = innerWidth, .height = 1 }, ' ', style);

        int const textWidth = stringWidth(text);
        if (textWidth + (descWidth > 0 ? 2 + descWidth : 0) > innerWidth)
        {
            int const shownTextWidth = putNarrowItemText(canvas, row, innerWidth, item, descWidth, style);
            putNarrowDescription(canvas, row, innerWidth, innerWidth - shownTextWidth, desc, descWidth);
            return;
        }

        putItemText(canvas, row, text, style, item.matchPositions);
        if (descWidth > 0)
            canvas.putString(row, 1 + innerWidth - descWidth, desc, canvas.theme().completionDesc);
    }
} // namespace

// ============================================================================
// Component Interface
// ============================================================================

void CompletionPopup::render(Canvas& canvas)
{
    if (!visible())
        return;

    auto const& theme = canvas.theme();

    // Calculate dimensions
    size_t const visibleCount = std::min(_selection.maxVisible(), _items.size());
    int const menuWidth = calculateWidth(canvas.width());
    int const menuHeight = static_cast<int>(visibleCount) + 2; // +2 for border

    _renderedHeight = menuHeight;
    _renderedWidth = menuWidth;

    int const innerWidth = menuWidth - 2; // Subtract borders

    canvas.drawBox(
        Rect { .x = 0, .y = 0, .width = menuWidth, .height = menuHeight }, _border, theme.dialogBorder);

    // Scroll indicator at top if needed
    if (_selection.scrollOffset() > 0)
        canvas.put(0, menuWidth - 2, "\u25B2", theme.textMuted);

    for (auto const i: std::views::iota(std::size_t { 0 }, visibleCount))
    {
        size_t const itemIndex = _selection.scrollOffset() + i;
        auto const& itemStyle =
            itemIndex == _selection.selected() ? theme.completionSelected : theme.completionItem;
        renderItemRow(
            canvas, static_cast<int>(i) + 1, innerWidth, _items[itemIndex], itemStyle); // +1: top border
    }

    // Scroll indicator at bottom if needed
    if (_selection.scrollOffset() + visibleCount < _items.size())
        canvas.put(menuHeight - 1, menuWidth - 2, "\u25BC", theme.textMuted);

    renderDetailPanel(canvas, menuWidth, menuHeight);
}

void CompletionPopup::renderDetailPanel(Canvas& canvas, int menuWidth, int menuHeight)
{
    auto const detailWidth = detailPanelWidth();
    auto const availableForDetail = canvas.width() - menuWidth;

    if (_detailContent.empty() || detailWidth <= 0 || availableForDetail < DetailMinWidth)
        return;

    auto const& theme = canvas.theme();
    auto const panelWidth = std::min(detailWidth, availableForDetail);
    auto const border = BorderChars::fromStyle(_border);

    // Replace main popup's right border with T-junctions for seamless merge
    canvas.put(0, menuWidth - 1, border.topT, theme.dialogBorder);
    canvas.put(menuHeight - 1, menuWidth - 1, border.bottomT, theme.dialogBorder);

    // Draw detail panel top border (from shared border to right edge)
    for (auto const col: std::views::iota(menuWidth, std::max(menuWidth, menuWidth + panelWidth - 1)))
        canvas.put(0, col, border.horizontal, theme.dialogBorder);
    canvas.put(0, menuWidth + panelWidth - 1, border.topRight, theme.dialogBorder);

    // Draw detail panel bottom border
    for (auto const col: std::views::iota(menuWidth, std::max(menuWidth, menuWidth + panelWidth - 1)))
        canvas.put(menuHeight - 1, col, border.horizontal, theme.dialogBorder);
    canvas.put(menuHeight - 1, menuWidth + panelWidth - 1, border.bottomRight, theme.dialogBorder);

    // Draw right border
    for (auto const row: std::views::iota(1, std::max(1, menuHeight - 1)))
        canvas.put(row, menuWidth + panelWidth - 1, border.vertical, theme.dialogBorder);

    // Fill detail panel interior with background
    auto const detailInnerWidth = panelWidth - 2; // minus shared border and right border
    for (auto const row: std::views::iota(1, std::max(1, menuHeight - 1)))
        canvas.fill(Rect { .x = menuWidth, .y = row, .width = detailInnerWidth, .height = 1 },
                    ' ',
                    theme.completionDetail);

    // Render styled detail content into a subcanvas
    auto const detailInnerHeight = menuHeight - 2;
    auto detailCanvas = canvas.subcanvas(
        Rect { .x = menuWidth, .y = 1, .width = detailInnerWidth, .height = detailInnerHeight });
    _detailContent.renderTo(detailCanvas, _detailScrollOffset, detailInnerHeight);

    _renderedWidth = menuWidth + panelWidth;
}

EventResult CompletionPopup::onEvent(InputEvent const& event)
{
    auto action = processEvent(event);

    switch (action)
    {
        case CompletionAction::Changed:
        case CompletionAction::Accepted: invalidate(); return EventResult::Handled;
        case CompletionAction::Dismissed:
            invalidate();
            return EventResult::Ignored; // Let parent handle the key that dismissed us
    }
    return EventResult::Ignored;
}

Size CompletionPopup::preferredSize() const
{
    if (_items.empty())
        return { .width = 0, .height = 0 };

    auto const visibleCount = std::min(_selection.maxVisible(), _items.size());
    auto width = calculateWidth(200);                       // Use large max for preferred size
    auto const height = static_cast<int>(visibleCount) + 2; // +2 for border

    // Add detail panel width (shared border means -1)
    auto const dpWidth = detailPanelWidth();
    if (dpWidth > 0)
        width += dpWidth - 1;

    return { .width = width, .height = height };
}

// ============================================================================
// Visibility and Items
// ============================================================================

void CompletionPopup::show(std::vector<completer::CompletionItem> items)
{
    _items = std::move(items);
    _selection.reset();
    _visible = !_items.empty();
    Component::setVisible(_visible);
    updateDetailContent();
}

void CompletionPopup::hide()
{
    _items.clear();
    _selection.reset();
    _visible = false;
    _renderedHeight = 0;
    _renderedWidth = 0;
    _detailContent.clear();
    _detailScrollOffset = 0;
    Component::setVisible(false);
}

void CompletionPopup::updateItems(std::vector<completer::CompletionItem> items)
{
    if (items.empty())
    {
        hide();
        return;
    }

    std::string previousSelection;
    if (_selection.selected() < _items.size())
        previousSelection = _items[_selection.selected()].text;

    _items = std::move(items);
    _selection.reset();

    if (!previousSelection.empty())
    {
        for (auto const i: std::views::iota(std::size_t { 0 }, _items.size()))
        {
            if (_items[i].text == previousSelection)
            {
                _selection.select(i, _items.size());
                _visible = true;
                Component::setVisible(true);
                updateDetailContent();
                return;
            }
        }
    }

    _visible = true;
    Component::setVisible(true);
    updateDetailContent();
}

bool CompletionPopup::visible() const noexcept
{
    return _visible && !_items.empty();
}

size_t CompletionPopup::itemCount() const noexcept
{
    return _items.size();
}

bool CompletionPopup::empty() const noexcept
{
    return _items.empty();
}

std::vector<completer::CompletionItem> const& CompletionPopup::items() const noexcept
{
    return _items;
}

// ============================================================================
// Selection
// ============================================================================

size_t CompletionPopup::selectedIndex() const noexcept
{
    return _selection.selected();
}

completer::CompletionItem const* CompletionPopup::selectedItem() const noexcept
{
    if (_items.empty())
        return nullptr;
    return &_items[_selection.selected()];
}

completer::CompletionItem const* CompletionPopup::itemAt(size_t index) const noexcept
{
    if (index >= _items.size())
        return nullptr;
    return &_items[index];
}

void CompletionPopup::selectNext()
{
    _selection.selectNext(_items.size());
    updateDetailContent();
}

void CompletionPopup::selectPrev()
{
    _selection.selectPrev(_items.size());
    updateDetailContent();
}

void CompletionPopup::pageDown()
{
    _selection.pageDown(_items.size());
    updateDetailContent();
}

void CompletionPopup::pageUp()
{
    _selection.pageUp(_items.size());
    updateDetailContent();
}

void CompletionPopup::selectFirst()
{
    _selection.selectFirst(_items.size());
    updateDetailContent();
}

void CompletionPopup::selectLast()
{
    _selection.selectLast(_items.size());
    updateDetailContent();
}

// ============================================================================
// Configuration
// ============================================================================

void CompletionPopup::setMaxVisible(int maxVisible)
{
    _selection.setMaxVisible(static_cast<size_t>(std::max(1, maxVisible)));
}

int CompletionPopup::maxVisible() const noexcept
{
    return static_cast<int>(_selection.maxVisible());
}

// ============================================================================
// Event Handling
// ============================================================================

CompletionAction CompletionPopup::processEvent(InputEvent const& event)
{
    if (!visible())
        return CompletionAction::Dismissed;

    if (auto const* key = std::get_if<KeyEvent>(&event))
        return handleKey(*key);

    return CompletionAction::Dismissed;
}

CompletionAction CompletionPopup::handleKey(KeyEvent const& key)
{
    // Navigation via shared key dispatch
    auto const nav = classifyNavigationKey(key);
    if (nav != PopupNavAction::None)
    {
        switch (nav)
        {
            case PopupNavAction::SelectNext: selectNext(); break;
            case PopupNavAction::SelectPrev: selectPrev(); break;
            case PopupNavAction::PageDown: pageDown(); break;
            case PopupNavAction::PageUp: pageUp(); break;
            case PopupNavAction::SelectFirst: selectFirst(); break;
            case PopupNavAction::SelectLast: selectLast(); break;
            case PopupNavAction::None: break;
        }
        return CompletionAction::Changed;
    }

    // Tab: auto-accept if only one item, otherwise cycle to next/previous
    if (key.key == KeyCode::Tab)
    {
        if (_items.size() == 1)
            return CompletionAction::Accepted;

        if (hasModifier(key.modifiers, Modifier::Shift))
            selectPrev();
        else
            selectNext();
        return CompletionAction::Changed;
    }

    if (key.key == KeyCode::Enter)
        return CompletionAction::Accepted;

    // Modifier-only keys should not dismiss the popup
    if (isModifierOnlyKey(key.key))
        return CompletionAction::Changed;

    // Any unhandled key dismisses the popup
    return CompletionAction::Dismissed;
}

// ============================================================================
// Rendering
// ============================================================================

int CompletionPopup::calculateWidth(int maxWidth) const
{
    if (_items.empty())
        return 0;

    int maxItemWidth = 0;
    for (auto const& item: _items)
    {
        int itemWidth =
            static_cast<int>(item.displayText.empty() ? item.text.size() : item.displayText.size());

        // Add description width if present
        if (!item.description.empty())
            itemWidth += 2 + static_cast<int>(item.description.size()); // "  " separator + description

        maxItemWidth = std::max(maxItemWidth, itemWidth);
    }

    // Add 4 for border (2) + padding (2)
    int const width = maxItemWidth + 4;
    return std::min(width, maxWidth);
}

int CompletionPopup::renderedHeight() const noexcept
{
    return _renderedHeight;
}

int CompletionPopup::renderedWidth() const noexcept
{
    return _renderedWidth;
}

void CompletionPopup::updateDetailContent()
{
    _detailScrollOffset = 0;

    if (_items.empty() || _selection.selected() >= _items.size())
    {
        _detailContent.clear();
        return;
    }

    auto const& detail = _items[_selection.selected()].detail;
    if (detail.empty())
    {
        _detailContent.clear();
        return;
    }

    // Parse markdown with width clamped to detail panel max
    _detailContent = StyledText::fromMarkdown(detail, DetailMaxWidth - 2);
}

int CompletionPopup::detailPanelWidth() const
{
    if (_detailContent.empty())
        return 0;

    // Content width + 2 (shared left border + right border)
    auto const contentWidth = std::min(_detailContent.maxLineWidth(), DetailMaxWidth - 2);
    return std::clamp(contentWidth + 2, DetailMinWidth, DetailMaxWidth);
}

} // namespace core::tui

/**
 * @file palette.cc
 * @brief Shared desktop controls and wrapped text rendering.
 */

#include "user/desktop/palette.h"

namespace XOS::MiniOS::User {

namespace {

/*
 * Bitmap metrics for paragraph glyphs and line spacing.
 */
constexpr int kAdvance = 12;
constexpr int kLine    = 21;

/**
 * @brief Returns the number of lines occupied by the given text.
 * @param text NUL-terminated ASCII string.
 * @param columns Maximum number of bytes on a line.
 * @return At least one line, including an empty final line when appropriate.
 */
int CountLines(const char* text, int columns) noexcept {
    int lines  = 1;
    int column = 0;
    for (; *text != '\0'; ++text) {
        if (*text == '\n' || column == columns) {
            ++lines;
            column = 0;
        }
        if (*text != '\n') {
            ++column;
        }
    }
    return lines;
}

}  // namespace

/**
 * @brief Wraps text into a bounded viewport and optionally scrolls to its insertion caret.
 * @param target Surface receiving only its current damage strip.
 * @param bounds Paragraph rectangle in screen coordinates.
 * @param text Borrowed NUL-terminated text.
 * @param showEnd Whether the final line must stay visible.
 * @param caret Whether to paint an insertion caret.
 */
void PaintParagraph(
    const Surface& target,
    Rect           bounds,
    const char*    text,
    bool           showEnd,
    bool           caret) noexcept {
    const int columns  = (bounds.width_ - 2) / kAdvance;
    const int maxLines = bounds.height_ / kLine;
    if (columns < 1 || columns >= 96 || maxLines == 0) {
        return;
    }

    const int lines = CountLines(text, columns);
    const int skip  = showEnd && lines > maxLines ? lines - maxLines : 0;
    for (int row = 0; row < lines && row < skip + maxLines; ++row) {
        char buffer[96];
        int  count = 0;
        while (*text != '\0' && *text != '\n' && count < columns) {
            buffer[count++] = *text++;
        }
        buffer[count] = '\0';
        if (*text == '\n') {
            ++text;
        }
        if (row < skip) {
            continue;
        }

        const int y = bounds.y_ + (row - skip) * kLine;
        target.DrawText(buffer, bounds.x_, y + 4, bounds.x_ + bounds.width_, kInk);
        if (caret && row == lines - 1) {
            target.Fill({bounds.x_ + count * kAdvance, y + 3, 2, 11}, kAccent);
        }
    }
}

/**
 * @brief Draws a compact action with high-contrast text.
 * @param target Surface receiving the action.
 * @param bounds Button geometry.
 * @param text Action label.
 * @param active Whether to use the primary fill.
 */
void PaintButton(const Surface& target, Rect bounds, const char* text, bool active) noexcept {
    target.Fill(bounds, active ? kAccent : kBorder);
    if (!active) {
        target.Fill({bounds.x_ + 1, bounds.y_ + 1, bounds.width_ - 2, bounds.height_ - 2}, kPaper);
    }
    target.DrawText(
        text,
        bounds.x_ + 10,
        bounds.y_ + (bounds.height_ - 12) / 2,
        bounds.x_ + bounds.width_ - 8,
        active ? kPaper : kInk);
}

}  // namespace XOS::MiniOS::User

/**
 * @file text-layout.cc
 * @brief UTF-8 decoding, greedy horizontal line breaking and cached glyph placement.
 */

#include "text-layout.h"
#include "../core/failure.h"
#include "../geometry/affine.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Picasso {
namespace {

/**
 * @brief One decoded scalar and its horizontal font metrics.
 */
struct Character {
    /**
     * @brief Decoded scalar, also distinguishing spaces and tab stops.
     */
    char32_t scalar_;

    /**
     * @brief Font-specific glyph identifier.
     */
    std::uint16_t glyph_;

    /**
     * @brief Ordinary horizontal advance, or one space advance for a tab.
     */
    double advance_;
};

/**
 * @brief Decodes one UTF-8 scalar, consuming one invalid lead byte on failure.
 * @param bytes UTF-8 source.
 * @param cursor Byte offset updated on return.
 * @return Unicode scalar or replacement character.
 */
char32_t Decode(std::string_view bytes, std::size_t& cursor) noexcept {
    const auto lead = static_cast<unsigned char>(bytes[cursor++]);
    if (lead < 128) {
        return lead;
    }
    const int count = lead >= 0xc2 && lead <= 0xdf   ? 1
                      : lead >= 0xe0 && lead <= 0xef ? 2
                      : lead >= 0xf0 && lead <= 0xf4 ? 3
                                                     : 0;
    if (!count || bytes.size() - cursor < static_cast<std::size_t>(count)) {
        return U'\ufffd';
    }
    char32_t scalar = lead & (0x7fu >> (count + 1));
    for (int i = 0; i < count; ++i) {
        const auto next = static_cast<unsigned char>(bytes[cursor + i]);
        if ((next & 0xc0) != 0x80) {
            return U'\ufffd';
        }
        scalar = scalar * 64 + (next & 63);
    }
    if ((count == 2 && scalar < 0x800) || (count == 3 && scalar < 0x10000) || scalar > 0x10ffff ||
        (scalar >= 0xd800 && scalar <= 0xdfff)) {
        return U'\ufffd';
    }
    cursor += count;
    return scalar;
}

/**
 * @brief Recognizes breakable horizontal spacing in this simple layout engine.
 * @param c Scalar to examine.
 * @return Whether wrapping can discard this separator.
 */
bool IsSpace(char32_t c) noexcept {
    return c == U' ' || c == U'\t';
}

/**
 * @brief Advances an ordinary character or moves to the next four-space tab stop.
 * @param c Retained glyph and space metrics.
 * @param x Advance from the beginning of the current line.
 * @return New pen position.
 */
double NextPen(const Character& c, double x) noexcept {
    if (c.scalar_ != U'\t' || c.advance_ == 0) {
        return x + c.advance_;
    }
    const double interval = 4 * c.advance_;
    return (std::floor(x / interval) + 1) * interval;
}

/**
 * @brief Reads one scalar and its advance without decoding the glyph outline.
 * @param text UTF-8 bytes up to the current paragraph end.
 * @param cursor Byte position, advanced after decoding.
 * @param cache Character mapping cache.
 * @param scale User units per font design unit.
 * @return Scalar, glyph index and advance used by measurement and placement.
 */
Character
ReadCharacter(std::string_view text, std::size_t& cursor, GlyphCache& cache, double scale) {
    const auto scalar = Decode(text, cursor);
    const auto entry  = cache.Lookup(scalar == U'\t' ? U' ' : scalar);
    return {scalar, entry.glyph_, entry.advance_units_ * scale};
}

/**
 * @brief Fits one line, rewinding to the last breakable separator when a word overflows.
 * @param paragraph Original UTF-8 prefix ending at the paragraph boundary.
 * @param start Next line's byte offset, advanced to the next retained character.
 * @param cache Font metrics for determining advances.
 * @param maxWidth Wrapping width in user units.
 * @param scale User units per font design unit.
 * @return Byte range and advance before alignment and vertical placement.
 */
TextLine FitLine(
    std::string_view paragraph,
    std::size_t&     start,
    GlyphCache&      cache,
    double           maxWidth,
    double           scale) {
    const auto first  = start;
    auto       cursor = start, gap = start;
    double     width = 0, beforeGap = 0;
    bool       previousSpace = true;
    while (cursor < paragraph.size()) {
        const auto byte  = cursor;
        const auto c     = ReadCharacter(paragraph, cursor, cache, scale);
        const bool space = IsSpace(c.scalar_);
        if (space && !previousSpace) {
            gap       = byte;
            beforeGap = width;
        }
        const auto next = NextPen(c, width);
        if (next > maxWidth && byte > first) {
            if (gap > first) {
                start = gap;
                while (start < paragraph.size() &&
                       IsSpace(static_cast<unsigned char>(paragraph[start]))) {
                    ++start;
                }
                return {first, gap, 0, 0, beforeGap};
            }
            start = byte;
            return {first, byte, 0, 0, width};
        }
        width         = next;
        previousSpace = space;
    }
    start = cursor;
    return {first, cursor, 0, 0, width};
}

/**
 * @brief Streams identical line breaks to the size-only and drawable layout entry points.
 * @param text Borrowed UTF-8 source.
 * @param cache Font mapping and advance data.
 * @param options Font size, wrapping width, alignment and spacing.
 * @param emit Receives one positioned line at a time.
 * @return Logical dimensions in user units.
 */
TextMetrics MeasureLines(
    std::string_view   text,
    GlyphCache&        cache,
    const TextOptions& options,
    const auto&        emit) {
    if (!(options.size_ > 0 && options.size_ <= 1048576 && options.max_width_ > 0 &&
          std::isfinite(options.line_height_) && options.line_height_ >= 0)) {
        Detail::Fail<std::invalid_argument>("Picasso invalid text layout options");
    }
    TextMetrics metrics;
    if (text.empty()) {
        return metrics;
    }
    const double scale       = options.size_ / cache.Font().UnitsPerEm();
    const auto   fontMetrics = cache.Font().Metrics(options.size_);
    const double spacing =
        options.line_height_ > 0 ? options.line_height_ : fontMetrics.line_height_;
    metrics.first_baseline_ =
        fontMetrics.ascent_ + (spacing - fontMetrics.ascent_ - fontMetrics.descent_) * 0.5;
    std::size_t start = 0;
    while (true) {
        const auto end       = text.find_first_of("\r\n", start);
        const auto paragraph = text.substr(0, end);
        do {
            auto         line  = FitLine(paragraph, start, cache, options.max_width_, scale);
            const double spare = std::isfinite(options.max_width_)
                                     ? std::max(0.0, options.max_width_ - line.width_)
                                     : 0.0;
            line.x_            = options.align_ == TextAlign::RIGHT    ? spare
                                 : options.align_ == TextAlign::CENTER ? spare * 0.5
                                                                       : 0;
            line.baseline_     = metrics.line_count_ * spacing;
            emit(line, scale);
            metrics.width_ = std::max(metrics.width_, line.width_);
            ++metrics.line_count_;
        } while (start < paragraph.size());
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
        if (text[end] == '\r' && start < text.size() && text[start] == '\n') {
            ++start;
        }
    }
    metrics.height_        = metrics.line_count_ * spacing;
    metrics.last_baseline_ = metrics.first_baseline_ + (metrics.line_count_ - 1) * spacing;
    return metrics;
}

/**
 * @brief Places the glyphs selected for one aligned line.
 * @param text Original UTF-8 source.
 * @param line Final byte range and baseline.
 * @param cache Font character mapping.
 * @param scale User units per design unit.
 * @param visit Receives each visible glyph and its origin in the layout.
 */
void PlaceLine(
    std::string_view text,
    const TextLine&  line,
    GlyphCache&      cache,
    double           scale,
    const auto&      visit) {
    double x = 0;
    for (auto cursor = line.byte_start_; cursor < line.byte_end_;) {
        const auto c = ReadCharacter(text, cursor, cache, scale);
        if (!IsSpace(c.scalar_)) {
            visit(c.glyph_, Point{x + line.x_, line.baseline_});
        }
        x = NextPen(c, x);
    }
}

}

/**
 * @brief Streams glyph placements without constructing a complete text outline.
 * @param text UTF-8 input.
 * @param cache Font character mapping and advances.
 * @param options Complete line layout settings.
 * @param context Callback state.
 * @param visit Receives each visible glyph index and its baseline-relative position.
 */
void TextLayout::VisitGlyphs(
    std::string_view   text,
    GlyphCache&        cache,
    const TextOptions& options,
    void*              context,
    void (*visit)(void*, std::uint16_t, Point)) {
    MeasureLines(text, cache, options, [&](const TextLine& line, double scale) {
        PlaceLine(text, line, cache, scale, [&](std::uint16_t glyph, Point origin) {
            visit(context, glyph, origin);
        });
    });
}

/**
 * @brief Exports the positioned glyphs without sharing mutable path state.
 * @param baseline User-space first baseline origin.
 * @return Independent path preserving all lines and curves.
 */
Path TextLayout::ToPath(Point baseline) const {
    return baseline.x_ == 0 && baseline.y_ == 0
               ? Outline()
               : TransformPath(Outline(), {.tx_ = baseline.x_, .ty_ = baseline.y_});
}

/**
 * @brief Measures line boxes using font advances and constant auxiliary storage.
 * @param text Borrowed UTF-8 string.
 * @param cache Selected font's character mapping cache.
 * @param options Font size, wrapping width, alignment and line spacing.
 * @return Longest line advance, summed line heights and number of lines.
 */
TextMetrics
TextLayout::Measure(std::string_view text, GlyphCache& cache, const TextOptions& options) {
    return MeasureLines(text, cache, options, [](const TextLine&, double) {});
}

/**
 * @brief Retains line metrics and places glyph outlines using the shared line breaker.
 * @param text UTF-8 bytes, borrowed only during construction.
 * @param cache Font metrics and reusable outlines.
 * @param options Font size, layout box and line spacing.
 */
TextLayout::TextLayout(std::string_view text, GlyphCache& cache, const TextOptions& options) {
    auto       outline = std::make_shared<Path>();
    const auto metrics =
        MeasureLines(text, cache, options, [&](const TextLine& line, double scale) {
            lines_.push_back(line);
            PlaceLine(text, line, cache, scale, [&](std::uint16_t index, Point origin) {
                const auto glyph = cache.Outline(index, options.size_);
                outline->Append(TransformPath(*glyph, {.tx_ = origin.x_, .ty_ = origin.y_}));
            });
        });
    outline_ = std::move(outline);
    width_   = metrics.width_;
    height_  = metrics.height_;
}

}

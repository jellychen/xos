/**
 * @file glyph-cache.cc
 * @brief Bounded character mapping and outline reuse at design and drawing scale.
 */

#include "glyph-cache.h"
#include "text-layout.h"

#include "../core/failure.h"
#include "../geometry/affine.h"

#include <functional>
#include <limits>
#include <stdexcept>

namespace XOS::Picasso {

/**
 * @brief Allocates fixed-size lookup slots according to the caller's font budget.
 * @param font Font borrowed by the cache.
 * @param options Limits for each tier.
 */
GlyphCache::GlyphCache(const TrueTypeFont& font, GlyphCacheOptions options)
    : font_(font),
      max_commands_(options.max_commands_per_entry_),
      mappings_(options.mapping_entries_),
      outlines_(max_commands_ == 0 ? 0 : options.outline_entries_),
      scaled_(max_commands_ == 0 ? 0 : options.scaled_entries_),
      max_layout_bytes_(options.max_layout_bytes_),
      mask_slots_(options.mask_bytes_ ? options.mask_entries_ : 0),
      mask_budget_(options.mask_bytes_),
      mask_limit_(options.max_mask_pixels_) {
}

/**
 * @brief Uses the same streaming line breaker as the drawing and path export operations.
 * @param text UTF-8 contents.
 * @param options Width, size, alignment and line spacing.
 * @return Logical dimensions and baselines in user units.
 */
TextMetrics GlyphCache::MeasureText(std::string_view text, const TextOptions& options) {
    return TextLayout::Measure(text, *this, options);
}

/**
 * @brief Reuses a short measured run by complete byte contents and formatting options.
 * @param text UTF-8 contents, borrowed for this call.
 * @param options Line layout and glyph size settings.
 * @return An immutable drawable layout even when the retention budget is exceeded.
 */
std::shared_ptr<const TextLayout> GlyphCache::Layout(
    std::string_view   text,
    const TextOptions& options) {
    if (layout_ && layout_options_ == options && layout_text_ == text) {
        return layout_;
    }
    auto result = std::make_shared<const TextLayout>(text, *this, options);
    if (max_layout_bytes_ && max_commands_ && text.size() <= max_layout_bytes_ &&
        result->Outline().Commands().size() <= max_commands_) {
        layout_text_.assign(text);
        layout_options_ = options;
        layout_         = result;
    }
    return result;
}

/**
 * @brief Uses a constant-time cache lookup before accessing the font mapping table.
 * @param codepoint Scalar to look up.
 * @return Mapped glyph or the font's missing glyph index.
 */
std::uint16_t GlyphCache::GlyphIndex(char32_t codepoint) {
    return Lookup(codepoint).glyph_;
}

/**
 * @brief Looks up the cmap and horizontal metrics only when the character is absent.
 * @param codepoint Unicode scalar to measure.
 * @return Font mapping and unscaled advance in one fixed-size record.
 */
GlyphMapping GlyphCache::Lookup(char32_t codepoint) {
    const auto resolve = [&] {
        const auto glyph = font_.GlyphIndex(codepoint);
        return GlyphMapping{codepoint, glyph, font_.HorizontalAdvanceUnits(glyph)};
    };
    if (mappings_.empty() || codepoint >= 0x110000) {
        return resolve();
    }
    /*
     * Mix the upper Unicode plane bits into the low bits used for small tables.
     */
    const std::size_t key  = static_cast<std::size_t>(codepoint ^ (codepoint >> 8));
    auto&             slot = mappings_[key % mappings_.size()];
    if (slot.scalar_ != codepoint) {
        slot = resolve();
    }
    return slot;
}

/**
 * @brief Reuses the same decoded path across all requested sizes.
 * @param glyph Glyph to decode upon a miss.
 * @return Outline in font em units.
 */
std::shared_ptr<const Path> GlyphCache::DesignOutline(std::uint16_t glyph) {
    Entry* slot = outlines_.empty() ? nullptr : &outlines_[glyph % outlines_.size()];
    if (slot && slot->path_ && slot->glyph_ == glyph) {
        return slot->path_;
    }
    auto result = std::make_shared<const Path>(font_.GlyphPath(glyph, {}, 1.0));
    if (slot && result->Commands().size() <= max_commands_) {
        *slot = {glyph, 0.0, result};
    }
    return result;
}

/**
 * @brief Looks up a sized path and uses shared design geometry when scaling is needed.
 * @param glyph Glyph to load.
 * @param size Requested positive em size.
 * @return Immutable baseline-relative path.
 */
std::shared_ptr<const Path> GlyphCache::Outline(std::uint16_t glyph, double size) {
    if (!(size > 0.0 && size <= 1048576.0)) {
        Detail::Fail<std::invalid_argument>("Picasso font size out of range");
    }
    Entry* slot = nullptr;
    if (!scaled_.empty()) {
        /*
         * Fold high bits before taking a slot. Some standard libraries hash
         * double by copying the bits, whose low bits coincide for integer sizes.
         */
        constexpr int kHalfBits = std::numeric_limits<std::size_t>::digits / 2;
        std::size_t   key       = std::hash<double>{}(size);
        key ^= key >> kHalfBits;
        key *= 0x9e3779b9u;
        key ^= (key >> kHalfBits) ^ (static_cast<std::size_t>(glyph) * 0x85ebca6bu);
        slot = &scaled_[key % scaled_.size()];
        if (slot->path_ && slot->glyph_ == glyph && slot->size_ == size) {
            return slot->path_;
        }
    }

    /*
     * When design caching is off, decode at the requested size to avoid an
     * unnecessary intermediate path and preserve the parser's coordinate range.
     */
    std::shared_ptr<const Path> result;
    if (outlines_.empty()) {
        result = std::make_shared<const Path>(font_.GlyphPath(glyph, {}, size));
    } else {
        const auto design = DesignOutline(glyph);
        const auto scale  = size;
        result            = scale == 1.0 ? design
                                         : std::make_shared<const Path>(
                                    TransformPath(*design, {.xx_ = scale, .yy_ = scale}));
    }
    if (slot && result->Commands().size() <= max_commands_) {
        *slot = {glyph, size, result};
    }
    return result;
}

}

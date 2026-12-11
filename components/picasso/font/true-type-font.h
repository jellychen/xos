/**
 * @file true-type-font.h
 * @brief Platform-independent Unicode mapping and scalable TrueType outlines.
 */

#ifndef XOS_PICASSO_FONT_TRUE_TYPE_FONT_H
#define XOS_PICASSO_FONT_TRUE_TYPE_FONT_H

#include "../geometry/path.h"
#include "font-metrics.h"

#include <cstdint>
#include <span>
#include <vector>

#if defined(XOS_PICASSO_HAS_FILE_IO)
#include <filesystem>
#endif

namespace XOS::Picasso {

/**
 * @brief Owns an sfnt font with TrueType outlines and Unicode character mapping.
 * @details Supports unhinted default outlines from glyf, with cmap formats 4 and 12.
 * Glyph operations also accept indices provided by a separate shaping engine.
 */
class TrueTypeFont {
public:

    /**
     * @brief Copies the font data and validates its directory and required tables.
     * @param bytes One complete TrueType-outline sfnt font.
     * @throws std::invalid_argument If the font format or table directory is invalid.
     */
    explicit TrueTypeFont(std::span<const std::uint8_t> bytes);

    /**
     * @brief Opens an owned font from application memory.
     * @param bytes Complete sfnt file, needed only during this call.
     * @return An independent font with validated mappings and metrics.
     */
    [[nodiscard]] static TrueTypeFont FromMemory(std::span<const std::uint8_t> bytes) {
        return TrueTypeFont(bytes);
    }

#if defined(XOS_PICASSO_HAS_FILE_IO)
    /**
     * @brief Loads a TrueType file into owned memory through a native filesystem path.
     * @param path Font file path, including Unicode paths supported by the host.
     * @return An independent font using the same parser as FromMemory.
     * @throws std::runtime_error On open, seek or read failure.
     * @throws std::invalid_argument For malformed font data.
     */
    [[nodiscard]] static TrueTypeFont FromFile(const std::filesystem::path& path);
#endif

    /**
     * @brief Maps a Unicode scalar to the default font glyph.
     * @param scalar Unicode scalar value.
     * @return Glyph index or zero when the character is missing.
     * @throws std::invalid_argument If the Unicode mapping subtable is malformed.
     */
    [[nodiscard]] std::uint16_t GlyphIndex(char32_t scalar) const;

    /**
     * @brief Reads the unhinted horizontal advance.
     * @param glyph Glyph index supplied by this font.
     * @param size Em height in output units.
     * @return Horizontal advance in the same units.
     * @throws std::invalid_argument If the glyph or size is out of range.
     */
    [[nodiscard]] double HorizontalAdvance(std::uint16_t glyph, double size) const;

    /**
     * @brief Reads the validated horizontal advance before scaling.
     * @param glyph Valid glyph index in this font.
     * @return Horizontal advance in font design units.
     */
    [[nodiscard]] std::uint16_t HorizontalAdvanceUnits(std::uint16_t glyph) const;

    /**
     * @brief Gets the font's scale denominator for converting design units to user units.
     * @return Positive number of font design units per em.
     */
    [[nodiscard]] unsigned UnitsPerEm() const noexcept {
        return units_per_em_;
    }

    /**
     * @brief Measures the font's ascent, descent, gap and baseline spacing at one em size.
     * @param size Positive font size in user units.
     * @return Scaled vertical metrics for top alignment and multi-font line layout.
     */
    [[nodiscard]] FontMetrics Metrics(double size) const;

    /**
     * @brief Gets the default baseline spacing from ascender, descender and line gap.
     * @param size Positive em size in user units.
     * @return Positive baseline spacing, using one em if the font specifies no usable spacing.
     */
    [[nodiscard]] double LineHeight(double size) const;

    /**
     * @brief Creates a glyph path positioned at the requested baseline.
     * @param glyph Glyph index supplied by this font.
     * @param baseline Origin on a y-down baseline.
     * @param size Em height in output units.
     * @return Closed glyph contours for winding fill.
     * @throws std::invalid_argument If the glyph or its outline is invalid.
     * @throws std::length_error If a composite glyph exceeds the decoding limit.
     */
    [[nodiscard]] Path GlyphPath(std::uint16_t glyph, Point baseline, double size) const;

private:

    /**
     * @brief Creates storage for a file read directly into the owning font.
     */
    TrueTypeFont() = default;

    /**
     * @brief Validates the owned font and resolves its required table ranges.
     */
    void Parse();

    /**
     * @brief Byte range of a font table within the owned storage.
     */
    struct Range {
        /**
         * @brief Table start as a byte offset from the beginning of the font.
         */
        std::size_t offset_ = 0;

        /**
         * @brief Table length in bytes.
         */
        std::size_t size_ = 0;
    };

    /**
     * @brief Owned immutable contents of the TrueType font.
     */
    std::vector<std::uint8_t> bytes_;

    /**
     * @brief Positive default baseline spacing in font design units.
     */
    int line_units_ = 0;

    /**
     * @brief Signed ascender above the baseline in design units.
     */
    std::int16_t ascender_ = 0;

    /**
     * @brief Signed descender below the baseline in design units.
     */
    std::int16_t descender_ = 0;

    /**
     * @brief Signed recommended extra line spacing in design units.
     */
    std::int16_t line_gap_ = 0;

    /**
     * @brief Byte range of the Unicode BMP character-to-glyph table.
     */
    Range cmap_bmp_;

    /**
     * @brief Byte range of the full Unicode character-to-glyph table.
     */
    Range cmap_full_;

    /**
     * @brief Byte range of the glyph offset table.
     */
    Range loca_;

    /**
     * @brief Byte range of the glyph descriptions.
     */
    Range glyphs_;

    /**
     * @brief Byte range of horizontal glyph metrics.
     */
    Range metrics_;

    /**
     * @brief Number of glyph IDs defined by the font.
     */
    std::uint16_t glyph_count_ = 0;

    /**
     * @brief Number of long horizontal metric records.
     */
    std::uint16_t metric_count_ = 0;

    /**
     * @brief Design units per em from the font header.
     */
    std::uint16_t units_per_em_ = 0;

    /**
     * @brief Whether loca uses 32-bit byte offsets.
     */
    bool long_offsets_ = false;
};

}

#endif

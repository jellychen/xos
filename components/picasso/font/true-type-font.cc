/**
 * @file true-type-font.cc
 * @brief TrueType sfnt directory, Unicode mappings and horizontal metrics.
 */

#include "true-type-font.h"

#if defined(XOS_PICASSO_HAS_FILE_IO)
#include <fstream>
#endif
#include "../core/failure.h"

#include "bytes.h"
#include "../geometry/glyph-outline.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

using Detail::Bytes;

/**
 * @brief Encodes a four-character big-endian sfnt table identifier.
 * @param tag Null-terminated four-character ASCII name.
 * @return Integer used in directory comparisons.
 */
constexpr std::uint32_t Tag(const char* tag) noexcept {
    return (static_cast<std::uint32_t>(tag[0]) << 24) | (static_cast<std::uint32_t>(tag[1]) << 16) |
           (static_cast<std::uint32_t>(tag[2]) << 8) | static_cast<std::uint32_t>(tag[3]);
}

/**
 * @brief Finds a scalar in a cmap format 4 segmented map.
 * @param table Selected Unicode subtable.
 * @param scalar BMP scalar value.
 * @return Mapped glyph index, or zero if absent.
 */
unsigned MapBmp(Bytes table, unsigned scalar) {
    const std::size_t segments = table.U16(6) / 2;
    const std::size_t begin    = 14;
    const std::size_t starts   = begin + 2 * segments + 2;
    const std::size_t deltas   = starts + 2 * segments;
    const std::size_t offsets  = deltas + 2 * segments;
    static_cast<void>(table.Slice(offsets, 2 * segments));

    /*
     * Locate the first segment whose end value reaches the requested code point.
     */
    std::size_t low  = 0;
    std::size_t high = segments;
    while (low < high) {
        const auto middle = low + (high - low) / 2;
        if (table.U16(begin + 2 * middle) < scalar) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low == segments) {
        return 0;
    }
    const unsigned start = table.U16(starts + 2 * low);
    if (scalar < start) {
        return 0;
    }
    const unsigned    delta = table.U16(deltas + 2 * low);
    const std::size_t field = offsets + 2 * low;
    const unsigned    range = table.U16(field);
    if (range == 0) {
        return (scalar + delta) & 0xffff;
    }
    const unsigned result = table.U16(field + range + 2 * (scalar - start));
    return result == 0 ? 0 : (result + delta) & 0xffff;
}

/**
 * @brief Finds a scalar in a cmap format 12 UCS-4 map.
 * @param table Selected full-range Unicode subtable.
 * @param scalar Unicode scalar.
 * @return Mapped glyph index, or zero if absent.
 */
unsigned MapFull(Bytes table, unsigned scalar) {
    const std::size_t     count      = table.U32(12);
    constexpr std::size_t kHeader    = 16;
    constexpr std::size_t kGroupSize = 12;
    if (count > (table.Size() - kHeader) / kGroupSize) {
        Detail::Fail<std::invalid_argument>("Picasso cmap group count is invalid");
    }
    std::size_t low  = 0;
    std::size_t high = count;
    while (low < high) {
        const auto middle = low + (high - low) / 2;
        const auto offset = kHeader + middle * kGroupSize;
        const auto start  = table.U32(offset);
        const auto end    = table.U32(offset + 4);
        if (scalar < start) {
            high = middle;
        } else if (scalar > end) {
            low = middle + 1;
        } else {
            const auto glyph = static_cast<std::uint64_t>(table.U32(offset + 8)) + scalar - start;
            return glyph <= 0xffff ? static_cast<unsigned>(glyph) : 0;
        }
    }
    return 0;
}

/**
 * @brief Validates parameters shared by outline and metric access.
 * @param glyph Glyph index to check.
 * @param glyphCount Total number of glyphs.
 * @param size Requested em size.
 */
void ValidateGlyph(unsigned glyph, unsigned glyphCount, double size) {
    if (glyph >= glyphCount || !(size > 0.0) || !std::isfinite(size) || size > 1048576.0) {
        Detail::Fail<std::invalid_argument>("Picasso font glyph or size out of range");
    }
}

}

/**
 * @brief Retains a checked TrueType-outline sfnt directory and selects Unicode maps.
 * @param bytes Input sfnt font.
 */
TrueTypeFont::TrueTypeFont(std::span<const std::uint8_t> bytes)
    : bytes_(bytes.begin(), bytes.end()) {
    Parse();
}

#if defined(XOS_PICASSO_HAS_FILE_IO)
/**
 * @brief Reads the file into its final byte storage before sharing the memory-font parser.
 * @param path Native font file path.
 * @return Fully validated font owning the loaded bytes.
 */
TrueTypeFont TrueTypeFont::FromFile(const std::filesystem::path& path) {
    std::ifstream        file(path, std::ios::binary | std::ios::ate);
    const std::streamoff length = file.tellg();
    if (length < 0 || !file.seekg(0)) {
        Detail::Fail<std::runtime_error>("Picasso could not open the font file");
    }
    TrueTypeFont font;
    if (static_cast<std::uintmax_t>(length) > font.bytes_.max_size() ||
        length > std::numeric_limits<std::streamsize>::max()) {
        Detail::Fail<std::length_error>("Picasso font file is too large");
    }
    font.bytes_.resize(static_cast<std::size_t>(length));
    if (length &&
        !file.read(
            reinterpret_cast<char*>(font.bytes_.data()), static_cast<std::streamsize>(length))) {
        Detail::Fail<std::runtime_error>("Picasso could not read the complete font file");
    }
    font.Parse();
    return font;
}
#endif

/**
 * @brief Validates the sfnt directory and selects the horizontal metrics and Unicode maps.
 */
void TrueTypeFont::Parse() {
    const Bytes data(bytes_);
    const auto  signature = data.U32(0);
    if (signature != 0x00010000 && signature != Tag("true")) {
        Detail::Fail<std::invalid_argument>("Picasso expects a TrueType-outline sfnt font");
    }
    const std::size_t count = data.U16(4);
    static_cast<void>(data.Slice(12, count * 16));

    /**
     * @brief Finds and validates a required sfnt table before storing its byte range.
     * @param tag Four-byte table identifier.
     * @return Validated table offset and length within the owned font.
     * @throws std::invalid_argument If the table is missing or truncated.
     */
    const auto findTable = [&data, count](std::uint32_t tag) {
        for (std::size_t index = 0; index < count; ++index) {
            const auto entry = 12 + index * 16;
            if (data.U32(entry) == tag) {
                const Range range{data.U32(entry + 8), data.U32(entry + 12)};
                static_cast<void>(data.Slice(range.offset_, range.size_));
                return range;
            }
        }
        Detail::Fail<std::invalid_argument>("Picasso font is missing a required table");
    };
    /**
     * @brief Borrows the bytes for one validated sfnt table.
     * @param tag Four-byte table identifier.
     * @return Checked slice of the owned font.
     * @throws std::invalid_argument If the table is missing or truncated.
     */
    const auto table = [&data, &findTable](std::uint32_t tag) {
        const auto range = findTable(tag);
        return data.Slice(range.offset_, range.size_);
    };
    const auto head       = table(Tag("head"));
    const auto locaFormat = head.I16(50);
    units_per_em_         = head.U16(18);
    glyph_count_          = table(Tag("maxp")).U16(4);
    const auto horizontal = table(Tag("hhea"));
    metric_count_         = horizontal.U16(34);
    ascender_             = horizontal.I16(4);
    descender_            = horizontal.I16(6);
    line_gap_             = horizontal.I16(8);
    line_units_           = ascender_ - descender_ + line_gap_;
    if (units_per_em_ < 16 || units_per_em_ > 16384 || glyph_count_ == 0 || metric_count_ == 0 ||
        metric_count_ > glyph_count_ || (locaFormat != 0 && locaFormat != 1)) {
        Detail::Fail<std::invalid_argument>("Picasso font table metrics are invalid");
    }
    long_offsets_ = locaFormat == 1;
    loca_         = findTable(Tag("loca"));
    glyphs_       = findTable(Tag("glyf"));
    metrics_      = findTable(Tag("hmtx"));
    if (loca_.size_ < (static_cast<std::size_t>(glyph_count_) + 1) * (long_offsets_ ? 4 : 2) ||
        metrics_.size_ < static_cast<std::size_t>(metric_count_) * 4 +
                             static_cast<std::size_t>(glyph_count_ - metric_count_) * 2) {
        Detail::Fail<std::invalid_argument>(
            "Picasso font metrics or glyph locations are truncated");
    }

    /*
     * Retain both cmap variants where present. A supplementary Unicode map takes precedence.
     */
    const auto        cmapRange     = findTable(Tag("cmap"));
    const auto        cmap          = data.Slice(cmapRange.offset_, cmapRange.size_);
    const std::size_t subtableCount = cmap.U16(2);
    static_cast<void>(cmap.Slice(4, subtableCount * 8));
    for (std::size_t index = 0; index < subtableCount; ++index) {
        const auto entry    = 4 + index * 8;
        const auto platform = cmap.U16(entry);
        const auto encoding = cmap.U16(entry + 2);
        if (platform != 0 && (platform != 3 || (encoding != 1 && encoding != 10))) {
            continue;
        }
        const auto relative = static_cast<std::size_t>(cmap.U32(entry + 4));
        const auto subtable =
            cmap.Slice(relative, relative <= cmap.Size() ? cmap.Size() - relative : 0);
        const auto format = subtable.U16(0);
        if (format == 4 && cmap_bmp_.size_ == 0) {
            const auto length = subtable.U16(2);
            static_cast<void>(subtable.Slice(0, length).Slice(0, 16));
            cmap_bmp_ = {cmapRange.offset_ + relative, length};
        } else if (format == 12 && cmap_full_.size_ == 0) {
            const auto length = subtable.U32(4);
            static_cast<void>(subtable.Slice(0, length).Slice(0, 16));
            cmap_full_ = {cmapRange.offset_ + relative, length};
        }
    }
    if (cmap_bmp_.size_ == 0 && cmap_full_.size_ == 0) {
        Detail::Fail<std::invalid_argument>("Picasso font has no Unicode cmap format 4 or 12");
    }
}

/**
 * @brief Scales all vertical metrics consistently with text layout's default line spacing.
 * @param size Positive font size in user units.
 * @return Ascent, descent, line gap and recommended line height.
 */
FontMetrics TrueTypeFont::Metrics(double size) const {
    const auto   height = LineHeight(size);
    const double scale  = size / units_per_em_;
    return {ascender_ * scale, -descender_ * scale, line_gap_ * scale, height};
}

/**
 * @brief Scales the font's hhea ascent, descent and line gap to user units.
 * @param size Positive em size.
 * @return Default distance between successive baselines.
 */
double TrueTypeFont::LineHeight(double size) const {
    ValidateGlyph(0, glyph_count_, size);
    return line_units_ > 0 ? size * line_units_ / units_per_em_ : size;
}

/**
 * @brief Resolves a Unicode scalar through the available maps.
 * @param scalar Unicode scalar value.
 * @return Glyph index, defaulting to the missing glyph.
 */
std::uint16_t TrueTypeFont::GlyphIndex(char32_t scalar) const {
    if (scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff)) {
        return 0;
    }
    const Bytes data(bytes_);
    unsigned    glyph = 0;
    if (cmap_full_.size_ != 0) {
        glyph = MapFull(data.Slice(cmap_full_.offset_, cmap_full_.size_), scalar);
    }
    if (glyph == 0 && scalar <= 0xffff && cmap_bmp_.size_ != 0) {
        glyph = MapBmp(data.Slice(cmap_bmp_.offset_, cmap_bmp_.size_), scalar);
    }
    return glyph < glyph_count_ ? static_cast<std::uint16_t>(glyph) : 0;
}

/**
 * @brief Returns the advance for a glyph index at the requested size.
 * @param glyph Glyph index.
 * @param size Em size in output units.
 * @return Horizontal advance in output units.
 */
double TrueTypeFont::HorizontalAdvance(std::uint16_t glyph, double size) const {
    ValidateGlyph(glyph, glyph_count_, size);
    return HorizontalAdvanceUnits(glyph) * (size / units_per_em_);
}

/**
 * @brief Resolves shared trailing advances in the validated horizontal metrics table.
 * @param glyph Valid glyph index in this font.
 * @return Unscaled advance in design units.
 */
std::uint16_t TrueTypeFont::HorizontalAdvanceUnits(std::uint16_t glyph) const {
    if (glyph >= glyph_count_) {
        Detail::Fail<std::invalid_argument>("Picasso glyph index out of range");
    }
    const auto index = std::min<unsigned>(glyph, metric_count_ - 1);
    return Bytes(bytes_).U16(metrics_.offset_ + 4 * index);
}

/**
 * @brief Produces a positioned path from the font's outline data.
 * @param glyph Glyph index.
 * @param baseline Origin for the glyph, with positive y downward.
 * @param size Em size in output units.
 * @return Path containing the glyph outline.
 */
Path TrueTypeFont::GlyphPath(std::uint16_t glyph, Point baseline, double size) const {
    ValidateGlyph(glyph, glyph_count_, size);
    if (!std::isfinite(baseline.x_) || !std::isfinite(baseline.y_)) {
        Detail::Fail<std::invalid_argument>("Picasso font baseline must be finite");
    }
    const Bytes data(bytes_);
    return Detail::DecodeGlyphOutline(
        data.Slice(glyphs_.offset_, glyphs_.size_),
        data.Slice(loca_.offset_, loca_.size_),
        long_offsets_,
        glyph_count_,
        glyph,
        baseline,
        size / units_per_em_);
}

}

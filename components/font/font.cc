/**
 * @file font.cc
 * @brief Keeps stb_truetype private and translates glyph paths without flattening them.
 */

#include "font.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <utility>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>

namespace XOS::Font {
namespace {

/**
 * @brief The parser addresses the file using signed byte offsets.
 */
constexpr auto kMaximumFileSize = std::numeric_limits<int>::max();

/**
 * @brief Read a big-endian short without alignment assumptions.
 * @param data At least two readable bytes.
 * @return Unsigned field value.
 */
std::uint16_t Read16(const std::uint8_t* data) noexcept {
    return static_cast<std::uint16_t>((data[0] << 8) | data[1]);
}

/**
 * @brief Combine two big-endian halves of a directory field.
 * @param data At least four readable bytes.
 * @return Unsigned field value.
 */
std::uint32_t Read32(const std::uint8_t* data) noexcept {
    return (static_cast<std::uint32_t>(Read16(data)) << 16) | Read16(data + 2);
}

/**
 * @brief Check the collection header and absolute table extents before parser initialization.
 * @param bytes Complete trusted file with a representable length.
 * @param index Requested zero-based face.
 * @return Directory offset or -1 for a malformed directory or missing face.
 */
int DirectoryOffset(std::span<const std::uint8_t> bytes, std::uint32_t index) noexcept {
    /*
     * Both directory forms have a twelve-byte prefix. Check the offset array before
     * letting stb resolve a collection member.
     */
    if (bytes.size() < 12 || index > kMaximumFileSize) {
        return -1;
    }
    if (std::memcmp(bytes.data(), "ttcf", 4) == 0 &&
        Read32(bytes.data() + 8) > (bytes.size() - 12) / 4) {
        return -1;
    }

    /*
     * A collection uses absolute offsets, even for tables shared by several faces.
     */
    const int offset = stbtt_GetFontOffsetForIndex(bytes.data(), static_cast<int>(index));
    if (offset < 0 || static_cast<std::size_t>(offset) > bytes.size() - 12) {
        return -1;
    }

    /*
     * Each sixteen-byte entry names a tag, checksum, file offset and byte length.
     */
    const auto* directory = bytes.data() + offset;
    const auto  count     = Read16(directory + 4);
    if (count > (bytes.size() - offset - 12) / 16) {
        return -1;
    }
    for (unsigned i = 0; i < count; ++i) {
        /*
         * Test ranges by subtraction so a wrapped length cannot pass.
         */
        const auto* entry = directory + 12 + 16 * i;
        const auto  start = Read32(entry + 8);
        const auto  size  = Read32(entry + 12);
        if (start > bytes.size() || size > bytes.size() - start) {
            return -1;
        }

        /*
         * Initialization reads fixed fields in the header and maximum profile, and
         * walks the encoding records to select a Unicode character map.
         */
        if ((std::memcmp(entry, "head", 4) == 0 &&
             (size < 54 || Read16(bytes.data() + start + 18) == 0)) ||
            (std::memcmp(entry, "maxp", 4) == 0 && size < 6) ||
            (std::memcmp(entry, "hhea", 4) == 0 && size < 36)) {
            return -1;
        }
        if (std::memcmp(entry, "cmap", 4) == 0) {
            /*
             * Each encoding record ends with an offset relative to the cmap header.
             */
            const auto* map = bytes.data() + start;
            if (size < 4 || Read16(map + 2) > (size - 4) / 8) {
                return -1;
            }
            for (unsigned j = 0; j < Read16(map + 2); ++j) {
                if (Read32(map + 8 + 8 * j) > size - 4) {
                    return -1;
                }
            }
        }
    }
    return offset;
}

/**
 * @brief Decode one Unicode scalar without allocating a second text buffer.
 * @param text Nonempty UTF-8 view advanced past the scalar on success.
 * @return Scalar value or no value for a truncated, overlong or illegal sequence.
 */
std::optional<char32_t> ConsumeUtf8(std::string_view& text) noexcept {
    /*
     * Classify valid leading bytes and reserve the correct number of payload bits.
     */
    const auto lead = static_cast<unsigned char>(text.front());
    if (lead < 0x80) {
        text.remove_prefix(1);
        return lead;
    }
    if (lead < 0xc2 || lead > 0xf4) {
        return std::nullopt;
    }

    /*
     * Continuations supply six bits each. Check the encoded length before indexing.
     */
    const unsigned count = lead < 0xe0 ? 2 : (lead < 0xf0 ? 3 : 4);
    char32_t       value = lead & (0x7f >> count);
    if (text.size() < count) {
        return std::nullopt;
    }
    for (unsigned i = 1; i < count; ++i) {
        /*
         * Only bytes with the 10 prefix can continue the current scalar.
         */
        const auto byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xc0) != 0x80) {
            return std::nullopt;
        }
        value = (value << 6) | (byte & 0x3f);
    }
    if ((count == 3 && value < 0x800) || (count == 4 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) {
        return std::nullopt;
    }
    text.remove_prefix(count);
    return value;
}

/**
 * @brief Transfer one glyph into model coordinates while preserving its curve degree.
 * @param info Immutable parser whose default allocator owns the temporary vertices.
 * @param glyph Nonzero glyph index in this face.
 * @param origin Horizontal pen location in font units.
 * @param scale Model units per font unit.
 * @param output Destination run, discarded by the caller on failure.
 * @return True for a decoded shape or an intentional blank such as a space.
 * @throws std::bad_alloc If the path cannot grow.
 * @throws std::length_error If the run exceeds container capacity.
 */
bool AppendGlyph(
    const stbtt_fontinfo& info,
    int                   glyph,
    double                origin,
    double                scale,
    Outline&              output) {
    /*
     * stb's default shape allocator uses malloc. Hold the vertices across vector growth.
     */
    stbtt_vertex* vertices = nullptr;
    const int     count    = stbtt_GetGlyphShape(&info, glyph, &vertices);
    const std::unique_ptr<stbtt_vertex, decltype(&std::free)> storage(vertices, &std::free);
    if (count <= 0) {
        return stbtt_IsGlyphEmpty(&info, glyph) != 0;
    }

    /*
     * Only read controls defined by the opcode. Unused fields can be uninitialized.
     */
    for (int i = 0; i < count; ++i) {
        /*
         * The pen is applied before scaling to avoid accumulating rounded advances.
         */
        const auto& vertex = vertices[i];
        Curve       curve;
        curve.end_ = scale * Point{origin + vertex.x, static_cast<double>(vertex.y)};
        switch (vertex.type) {
        case STBTT_vmove: curve.verb_ = Verb::MOVE; break;
        case STBTT_vline: curve.verb_ = Verb::LINE; break;
        case STBTT_vcubic:
            curve.second_ = scale * Point{origin + vertex.cx1, static_cast<double>(vertex.cy1)};
            [[fallthrough]];
        case STBTT_vcurve:
            curve.verb_  = vertex.type == STBTT_vcurve ? Verb::QUADRATIC : Verb::CUBIC;
            curve.first_ = scale * Point{origin + vertex.cx, static_cast<double>(vertex.cy)};
            break;
        default: return false;
        }

        /*
         * A finite scale can still overflow when multiplied by a large pen position.
         * Unused controls are zero-initialized by Curve.
         */
        const auto finite = [](Point p) { return std::isfinite(p.x_) && std::isfinite(p.y_); };
        if (!finite(curve.end_) || !finite(curve.first_) || !finite(curve.second_)) {
            return false;
        }
        output.push_back(curve);
    }
    return true;
}

}

/**
 * @brief Take over the buffer before initializing any pointers into it.
 * @param bytes File storage owned by the new face.
 * @throws std::bad_alloc If the parser cannot be allocated.
 */
Face::Face(std::vector<std::uint8_t>&& bytes)
    : bytes_(std::move(bytes)), info_(std::make_unique<stbtt_fontinfo>()) {
}

/**
 * @brief Destroy the parser where its complete type is visible.
 */
Face::~Face() = default;

/**
 * @brief Initialize a face after checking the directory and mapping format.
 * @param bytes File contents transferred into the face.
 * @param index Collection member to resolve.
 * @return Initialized face or nullptr for unsupported input.
 * @throws std::bad_alloc If face allocation fails.
 */
FontHandle Face::Open(std::vector<std::uint8_t>&& bytes, std::uint32_t index) {
    /*
     * Resolve the offset before moving the buffer into permanent storage.
     */
    const int offset = DirectoryOffset(bytes, index);
    if (offset < 0) {
        return nullptr;
    }

    /*
     * Reject character map formats on which the parser would assert during lookup.
     */
    auto face = std::shared_ptr<Face>(new Face(std::move(bytes)));
    if (!stbtt_InitFont(face->info_.get(), face->bytes_.data(), offset)) {
        return nullptr;
    }
    switch (Read16(face->bytes_.data() + face->info_->index_map)) {
    case 0:
    case 4:
    case 6:
    case 12:
    case 13: return face;
    default: return nullptr;
    }
}

/**
 * @brief Read directly into the eventual backing buffer, rejecting short reads.
 * @param path File to open in binary mode.
 * @param index Requested collection member.
 * @return Owned face or nullptr on read or initialization failure.
 * @throws std::bad_alloc If the file or face cannot be allocated.
 */
FontHandle Face::FromFile(const std::filesystem::path& path, std::uint32_t index) {
    /*
     * Reject a truncated native name before the stream opens a different file.
     */
    if (path.native().find(std::filesystem::path::value_type{}) != path.native().npos) {
        return nullptr;
    }

    /*
     * A failed open or seek yields a negative position.
     */
    std::ifstream        file(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > kMaximumFileSize) {
        return nullptr;
    }

    /*
     * A concurrent truncation must not leave a partially initialized face.
     */
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!file.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size)) {
        return nullptr;
    }
    return Open(std::move(bytes), index);
}

/**
 * @brief Isolate the parser from subsequent edits to caller storage.
 * @param bytes Borrowed complete font file.
 * @param index Requested collection member.
 * @return Owned face or nullptr on size or format failure.
 * @throws std::bad_alloc If copying or initializing the face fails.
 */
FontHandle Face::FromMemory(std::span<const std::uint8_t> bytes, std::uint32_t index) {
    if (bytes.empty() || bytes.size() > kMaximumFileSize) {
        return nullptr;
    }
    return Open({bytes.begin(), bytes.end()}, index);
}

/**
 * @brief Measure the baseline distance including blank glyphs and pair kerning.
 * @param text UTF-8 run borrowed for this call.
 * @param emSize Positive finite em size in model units.
 * @return Horizontal advance or no value for invalid text, size or metrics.
 */
std::optional<double> Face::GetTextAdvance(std::string_view text, double emSize) const {
    return Layout(text, emSize, nullptr);
}

/**
 * @brief Decode one horizontal run and preserve its curve commands.
 * @param text UTF-8 scalar sequence in drawing order.
 * @param emSize Positive finite em size in model units.
 * @return Owned path or no value if any glyph cannot be resolved.
 * @throws std::bad_alloc If curve allocation fails.
 * @throws std::length_error If the outline exceeds container capacity.
 */
std::optional<Outline> Face::GetOutline(std::string_view text, double emSize) const {
    Outline result;
    if (!Layout(text, emSize, &result)) {
        return std::nullopt;
    }
    return result;
}

/**
 * @brief Accumulate advances in design units, optionally extracting each positioned glyph.
 * @param text UTF-8 run borrowed for this call.
 * @param emSize Positive finite em size in model units.
 * @param output Optional destination for the positioned curves.
 * @return Finite advance or no value if the run cannot be laid out.
 * @throws std::bad_alloc If curve allocation fails.
 * @throws std::length_error If the outline exceeds container capacity.
 */
std::optional<double> Face::Layout(std::string_view text, double emSize, Outline* output) const {
    /*
     * Read the integer em denominator directly to avoid float rounding on CFF fonts.
     */
    const double scale = emSize / Read16(bytes_.data() + info_->head + 18);
    if (!(scale > 0.0) || !std::isfinite(scale)) {
        return std::nullopt;
    }

    /*
     * Preserve a previous glyph for kerning across the entire line, including spaces.
     */
    double pen      = 0.0;
    int    previous = 0;
    while (!text.empty()) {
        /*
         * A missing character must not silently become a .notdef solid.
         */
        const auto scalar = ConsumeUtf8(text);
        if (!scalar) {
            return std::nullopt;
        }

        /*
         * Only mapped indices within the face may reach the shape and metric tables.
         */
        const int glyph = stbtt_FindGlyphIndex(info_.get(), static_cast<int>(*scalar));
        if (glyph <= 0 || glyph >= info_->numGlyphs) {
            return std::nullopt;
        }
        if (previous != 0) {
            pen += stbtt_GetGlyphKernAdvance(info_.get(), previous, glyph);
        }
        if (output && !AppendGlyph(*info_, glyph, pen, scale, *output)) {
            return std::nullopt;
        }

        /*
         * Blank glyphs still contribute their full advance.
         */
        int advance = 0;
        stbtt_GetGlyphHMetrics(info_.get(), glyph, &advance, nullptr);
        pen += advance;
        previous = glyph;
    }
    const double advance = pen * scale;
    if (!std::isfinite(advance)) {
        return std::nullopt;
    }
    return advance;
}

/**
 * @brief Keep the extracted path alive until the solid owns all its vertices.
 * @param text UTF-8 glyph run.
 * @param emSize Size of one em in model units.
 * @param options Requested extrusion and sampling settings.
 * @return Independent solid or no value if either stage fails.
 * @throws std::bad_alloc If path or mesh allocation fails.
 * @throws std::length_error If a buffer exceeds container capacity.
 */
std::optional<Mesh> Face::GetMesh(std::string_view text, double emSize, const Extrusion& options)
    const {
    /*
     * Reuse the same curve path exposed to callers that need multiple resolutions.
     */
    const auto outline = GetOutline(text, emSize);
    return outline ? Extrude(*outline, options) : std::nullopt;
}

}

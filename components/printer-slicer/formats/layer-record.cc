/**
 * @file
 * @brief Encodes and decodes one bounded, checksummed, little-endian slice layer.
 */

#include "../layer-record.h"

#include "../geometry/path-widths.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <istream>
#include <limits>
#include <ostream>
#include <span>
#include <stdexcept>

namespace XOS::PrinterSlicer {

namespace {

/**
 * @brief File signature, format version and reserved bytes.
 */
constexpr std::array<char, 8> kSignature{'P', 'S', 'L', 'Y', 1, 0, 0, 0};
/**
 * @brief Maximum uncompressed bytes per record (256 MiB), independent of the number of layers.
 */
constexpr std::size_t kLimit = 256u << 20;
/**
 * @brief Portable IEEE CRC-32 lookup table for the complete payload.
 */
constexpr auto kCrcTable = [] {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        auto value = i;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value >> 1) ^ ((value & 1u) ? 0xedb88320u : 0u);
        }
        table[i] = value;
    }
    return table;
}();

/**
 * @brief Checks payload integrity across platforms.
 * @param data Payload bytes.
 * @return IEEE CRC-32.
 */
std::uint32_t Checksum(std::span<const char> data) noexcept {
    std::uint32_t crc = 0xffffffffu;
    for (const auto byte : data) {
        crc = kCrcTable[(crc ^ static_cast<unsigned char>(byte)) & 255u] ^ (crc >> 8);
    }
    return ~crc;
}

/**
 * @brief Rejects malformed or unsupported record contents before publishing them.
 * @param valid Format or geometry invariant.
 */
void Require(bool valid) {
    if (!valid) {
        throw SliceError{ErrorCode::INVALID_LAYER_DATA, "Invalid slice layer record."};
    }
}

/**
 * @brief Appends a bounded unsigned little-endian value.
 * @param bytes Destination buffer.
 * @param value Unsigned integer or encoded double.
 * @param width Byte width.
 */
void Put(std::vector<char>& bytes, std::uint64_t value, unsigned width) {
    if (bytes.size() > kLimit - width) {
        throw SliceError{ErrorCode::RESOURCE_LIMIT, "Slice layer exceeds the record size limit."};
    }
    for (unsigned i = 0; i < width; ++i) {
        bytes.push_back(std::bit_cast<char>(static_cast<std::uint8_t>(value)));
        value >>= 8;
    }
}

/**
 * @brief Encodes a finite double as its exact binary64 representation.
 * @param bytes Destination buffer.
 * @param value Coordinate, height or width.
 */
void PutReal(std::vector<char>& bytes, double value) {
    static_assert(std::numeric_limits<double>::is_iec559);
    Require(std::isfinite(value));
    Put(bytes, std::bit_cast<std::uint64_t>(value), 8);
}

/**
 * @brief Writes a length-prefixed array of XY coordinates.
 * @param bytes Destination buffer.
 * @param points Source coordinates.
 */
void PutPoints(std::vector<char>& bytes, std::span<const glm::dvec2> points) {
    if (points.size() > (kLimit - bytes.size()) / 16) {
        throw SliceError{ErrorCode::RESOURCE_LIMIT, "Too many points for one slice record."};
    }
    Put(bytes, points.size(), 4);
    for (const auto point : points) {
        PutReal(bytes, point.x);
        PutReal(bytes, point.y);
    }
}

/**
 * @brief Bounds each read and container count by the verified payload size.
 */
class Cursor {
public:

    /**
     * @brief Borrows bytes for the lifetime of the current decode.
     * @param bytes Verified payload, or fixed-width header fields.
     */
    explicit Cursor(std::span<const char> bytes) noexcept : bytes_(bytes) {
    }

    /**
     * @brief Reads an unsigned little-endian integer.
     * @param width Wire width in bytes.
     * @return Decoded unsigned integer.
     */
    std::uint64_t Take(unsigned width) {
        Require(width <= bytes_.size());
        std::uint64_t value = 0;
        for (unsigned i = 0; i < width; ++i) {
            value |= std::uint64_t(static_cast<unsigned char>(bytes_[i])) << (i * 8u);
        }
        bytes_ = bytes_.subspan(width);
        return value;
    }

    /**
     * @brief Reads a finite binary64.
     * @return Exact source value.
     */
    double Real() {
        const double value = std::bit_cast<double>(Take(8));
        Require(std::isfinite(value));
        return value;
    }

    /**
     * @brief Checks an array count before allocating or iterating.
     * @param minimum Least wire bytes consumed per element.
     * @return Representable element count.
     */
    std::size_t Count(std::size_t minimum) {
        const auto count = Take(4);
        Require(count <= bytes_.size() / minimum);
        return static_cast<std::size_t>(count);
    }

    /**
     * @brief Reads an ordered planar coordinate array.
     * @return Owned points.
     */
    std::vector<glm::dvec2> Points() {
        std::vector<glm::dvec2> points(Count(16));
        for (auto& point : points) {
            point = {Real(), Real()};
        }
        return points;
    }

    /**
     * @brief Checks for unexpected trailing payload.
     * @return True after consuming every verified byte.
     */
    bool Empty() const noexcept {
        return bytes_.empty();
    }

private:

    /**
     * @brief Remaining verified bytes in this record.
     */
    std::span<const char> bytes_;
};

/**
 * @brief Selects role-tagged extrusion for the requested record.
 * @param part Record content selector.
 * @param role Deposited feature.
 * @return True if this stroke belongs to the record.
 */
bool Includes(LayerPart part, PathRole role) noexcept {
    return part == LayerPart::ALL || (part == LayerPart::SUPPORT) == IsSupport(role);
}

/**
 * @brief Checks layer heights before writing and after reading.
 * @param layer Source or decoded layer.
 */
void CheckHeights(const Layer& layer) {
    Require(
        layer.bottom_z_ >= 0.0 && layer.bottom_z_ < layer.top_z_ &&
        layer.sample_z_ > layer.bottom_z_ && layer.sample_z_ < layer.top_z_);
}

/**
 * @brief Checks feature tags, printable widths and minimum path vertex count.
 * @param path Source or decoded stroke.
 * @param height Deposition thickness in millimeters.
 */
void CheckPath(const Toolpath& path, double height) {
    Require(
        path.role_ >= PathRole::OUTER_WALL && path.role_ <= PathRole::IRONING &&
        path.support_form_ >= SupportForm::NONE && path.support_form_ <= SupportForm::GUSSET &&
        path.points_.size() >= (path.closed_ ? 3u : 2u) && Detail::HasValidWidths(path, height));
}

/**
 * @brief Encodes a single selection without copying its source layer.
 * @param bytes Destination for the version-one payload.
 * @param layer Source data.
 * @param index Global layer index.
 * @param part Record content selector.
 */
void Encode(std::vector<char>& bytes, const Layer& layer, std::size_t index, LayerPart part) {
    Require(part <= LayerPart::SUPPORT);
    CheckHeights(layer);
    const bool model   = part != LayerPart::SUPPORT;
    const bool support = part != LayerPart::MODEL;
    Put(bytes, index, 8);
    Put(bytes, static_cast<unsigned>(part), 1);
    Put(bytes, model && layer.has_unresolved_walls_, 1);
    for (double z : {layer.bottom_z_, layer.top_z_, layer.sample_z_}) {
        PutReal(bytes, z);
    }
    const auto contours = model ? layer.contours_.size() : 0;
    const auto paths    = std::ranges::count_if(
        layer.paths_, [part](const auto& path) { return Includes(part, path.role_); });
    const auto contacts = support ? layer.support_contacts_.size() : 0;
    if (contours > kLimit / 57 || static_cast<std::size_t>(paths) > kLimit / 51 ||
        contacts > kLimit / 48) {
        throw SliceError{ErrorCode::RESOURCE_LIMIT, "Too many entries for a layer record."};
    }
    Put(bytes, contours, 4);
    if (model) {
        for (const auto& contour : layer.contours_) {
            Require(contour.points_.size() >= 3);
            Put(bytes, (contour.hole_ ? 1u : 0u) | (contour.sealed_void_ ? 2u : 0u), 1);
            Put(bytes, contour.shell_, 4);
            PutPoints(bytes, contour.points_);
        }
    }
    Put(bytes, static_cast<std::size_t>(paths), 4);
    for (const auto& path : layer.paths_) {
        if (!Includes(part, path.role_)) {
            continue;
        }
        CheckPath(path, layer.top_z_ - layer.bottom_z_);
        Put(bytes, static_cast<unsigned>(path.role_), 1);
        Put(bytes, static_cast<unsigned>(path.support_form_), 1);
        Put(bytes, path.closed_, 1);
        PutReal(bytes, path.width_);
        PutPoints(bytes, path.points_);
        Put(bytes, path.segment_widths_.size(), 4);
        for (double width : path.segment_widths_) {
            PutReal(bytes, width);
        }
    }
    Put(bytes, contacts, 4);
    if (support) {
        for (const auto& site : layer.support_contacts_) {
            for (double v :
                 {site.sampled_.x,
                  site.sampled_.y,
                  site.sampled_.z,
                  site.position_.x,
                  site.position_.y}) {
                PutReal(bytes, v);
            }
            Put(bytes,
                site.support_layer_ == std::numeric_limits<std::size_t>::max()
                    ? std::numeric_limits<std::uint64_t>::max()
                    : site.support_layer_,
                8);
        }
    }
}

/**
 * @brief Reconstructs an owned layer after checksum verification.
 * @param cursor Bounded payload reader.
 * @return Decoded record preserving source path order.
 */
LayerRecord Decode(Cursor& cursor) {
    LayerRecord record;
    auto&       layer = record.layer_;
    const auto  index = cursor.Take(8);
    Require(index <= std::numeric_limits<std::size_t>::max());
    record.index_         = static_cast<std::size_t>(index);
    record.part_          = static_cast<LayerPart>(cursor.Take(1));
    const auto unresolved = cursor.Take(1);
    Require(
        record.part_ <= LayerPart::SUPPORT && unresolved <= 1 &&
        (record.part_ != LayerPart::SUPPORT || !unresolved));
    layer.has_unresolved_walls_ = unresolved != 0;
    layer.bottom_z_             = cursor.Real();
    layer.top_z_                = cursor.Real();
    layer.sample_z_             = cursor.Real();
    CheckHeights(layer);
    const auto contours = cursor.Count(57);
    Require(!contours || record.part_ != LayerPart::SUPPORT);
    for (std::size_t i = 0; i < contours; ++i) {
        auto&      contour = layer.contours_.emplace_back();
        const auto flags   = cursor.Take(1);
        Require(flags <= 3);
        contour.hole_        = (flags & 1u) != 0;
        contour.sealed_void_ = (flags & 2u) != 0;
        contour.shell_       = static_cast<std::uint32_t>(cursor.Take(4));
        contour.points_      = cursor.Points();
        Require(contour.points_.size() >= 3);
    }
    const auto paths = cursor.Count(51);
    for (std::size_t i = 0; i < paths; ++i) {
        auto& path         = layer.paths_.emplace_back();
        path.role_         = static_cast<PathRole>(cursor.Take(1));
        path.support_form_ = static_cast<SupportForm>(cursor.Take(1));
        const auto closed  = cursor.Take(1);
        Require(closed <= 1 && Includes(record.part_, path.role_));
        path.closed_      = closed != 0;
        path.width_       = cursor.Real();
        path.points_      = cursor.Points();
        const auto widths = cursor.Count(8);
        Require(!widths || widths == path.SegmentCount());
        path.segment_widths_.resize(widths);
        for (auto& width : path.segment_widths_) {
            width = cursor.Real();
        }
        CheckPath(path, layer.top_z_ - layer.bottom_z_);
    }
    const auto contacts = cursor.Count(48);
    Require(!contacts || record.part_ != LayerPart::MODEL);
    layer.support_contacts_.resize(contacts);
    for (auto& site : layer.support_contacts_) {
        site.sampled_     = {cursor.Real(), cursor.Real(), cursor.Real()};
        site.position_    = {cursor.Real(), cursor.Real()};
        const auto target = cursor.Take(8);
        Require(
            target == std::numeric_limits<std::uint64_t>::max() ||
            target <= std::numeric_limits<std::size_t>::max());
        site.support_layer_ = target == std::numeric_limits<std::uint64_t>::max()
                                  ? std::numeric_limits<std::size_t>::max()
                                  : static_cast<std::size_t>(target);
    }
    Require(cursor.Empty());
    return record;
}

}

/**
 * @brief Writes the complete, validated payload and its checksum to the caller's binary stream.
 * @param output Binary destination.
 * @param layer Source layer.
 * @param index Global layer number.
 * @param part Geometry selection.
 * @return NONE on success or a structured error.
 */
SliceError
WriteLayer(std::ostream& output, const Layer& layer, std::size_t index, LayerPart part) noexcept {
    try {
        std::vector<char> payload;
        Encode(payload, layer, index, part);
        std::vector<char> header(kSignature.begin(), kSignature.end());
        Put(header, payload.size(), 4);
        Put(header, Checksum(payload), 4);
        output.write(header.data(), static_cast<std::streamsize>(header.size()));
        output.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        if (output) {
            return {};
        }
    } catch (SliceError error) {
        error.index_ = index;
        return error;
    } catch (const std::bad_alloc&) {
        return {ErrorCode::RESOURCE_LIMIT, "Unable to allocate the slice layer record.", index};
    } catch (const std::length_error&) {
        return {ErrorCode::RESOURCE_LIMIT, "Slice layer exceeds container capacity.", index};
    } catch (...) {
        return {ErrorCode::IO_ERROR, "Layer output stream failed.", index};
    }
    return {ErrorCode::IO_ERROR, "Layer output stream failed.", index};
}

/**
 * @brief Verifies framing, checksum, and geometry before returning a layer.
 * @param input Binary stream containing at least one independent record.
 * @return Decoded record or a structured format, I/O or resource error.
 */
std::variant<LayerRecord, SliceError> ReadLayer(std::istream& input) noexcept {
    try {
        std::array<char, 16> header{};
        if (input.read(header.data(), header.size())) {
            Require(std::equal(kSignature.begin(), kSignature.end(), header.begin()));
            Cursor     fields{std::span<const char>(header).subspan(8)};
            const auto size = fields.Take(4);
            const auto crc  = fields.Take(4);
            if (size > kLimit) {
                return SliceError{
                    ErrorCode::RESOURCE_LIMIT, "Slice layer exceeds the record size limit."};
            }
            // Only allocate bytes actually present. A corrupt length cannot reserve a large buffer.
            std::vector<char>       payload;
            std::array<char, 16384> chunk;
            while (payload.size() < size) {
                const auto count = static_cast<std::streamsize>(
                    std::min<std::uint64_t>(chunk.size(), size - payload.size()));
                if (!input.read(chunk.data(), count)) {
                    break;
                }
                payload.insert(payload.end(), chunk.begin(), chunk.begin() + count);
            }
            if (input) {
                Require(Checksum(payload) == crc);
                Cursor cursor(payload);
                return Decode(cursor);
            }
        }
    } catch (const SliceError& error) {
        return error;
    } catch (const std::bad_alloc&) {
        return SliceError{ErrorCode::RESOURCE_LIMIT, "Unable to allocate slice layer data."};
    } catch (const std::length_error&) {
        return SliceError{ErrorCode::RESOURCE_LIMIT, "Slice layer exceeds container capacity."};
    } catch (...) {
        if (!input.eof() || input.bad()) {
            return SliceError{ErrorCode::IO_ERROR, "Layer input stream failed."};
        }
    }
    if (input.eof() && !input.bad()) {
        return SliceError{ErrorCode::INVALID_LAYER_DATA, "Truncated slice layer record."};
    }
    return SliceError{ErrorCode::IO_ERROR, "Layer input stream failed."};
}

}

/**
 * @file scan-field.cc
 * @brief Maps numeric scan columns to double positions, aligned attributes and RGB.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "scan-field.h"

#include <limits>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Converts fixed-width scalars without unaligned loads or rounding large identifiers.
 * @param p First byte of the field.
 * @param big Whether bytes are most significant first.
 * @param value Resulting finite double.
 * @return False when conversion could lose data.
 */
bool ScanField::Decode(const char* p, bool big, double& value) const noexcept {
    if (kind_ == 'F') {
        value = size_ == 4 ? ReadValue<float>(p, big) : ReadValue<double>(p, big);
        return std::isfinite(value);
    }
    if (size_ == 8) {
        constexpr std::int64_t kExact = std::int64_t{1} << 53;
        if (kind_ == 'I') {
            auto n = ReadValue<std::int64_t>(p, big);
            if (n < -kExact || n > kExact) {
                return false;
            }
            value = double(n);
        } else {
            auto n = ReadValue<std::uint64_t>(p, big);
            if (n > std::uint64_t(kExact)) {
                return false;
            }
            value = double(n);
        }
        return true;
    }
    if (kind_ == 'I') {
        value = size_ == 1   ? ReadValue<std::int8_t>(p)
                : size_ == 2 ? ReadValue<std::int16_t>(p, big)
                             : ReadValue<std::int32_t>(p, big);
    } else {
        value = size_ == 1   ? ReadValue<std::uint8_t>(p)
                : size_ == 2 ? ReadValue<std::uint16_t>(p, big)
                             : ReadValue<std::uint32_t>(p, big);
    }
    return true;
}

/**
 * @brief Enforces integer and floating point domains on textual values.
 * @param token One property value.
 * @param value Parsed scalar.
 * @return False for overflow, malformed values and infinities.
 */
bool ScanField::Parse(std::string_view token, double& value) const noexcept {
    if (kind_ == 'F') {
        return Number(token, value) &&
               (size_ == 8 || std::abs(value) <= std::numeric_limits<float>::max());
    }
    constexpr std::int64_t kExact = std::int64_t{1} << 53;
    std::int64_t           n;
    if (!Number(token, n) || n < -kExact || n > kExact) {
        return false;
    }
    value = double(n);
    if (size_ == 8) {
        return kind_ == 'I' || n >= 0;
    }
    const auto bound = std::int64_t{1} << (size_ * 8 - (kind_ == 'I'));
    return n < bound && n >= (kind_ == 'I' ? -bound : 0);
}

namespace {
/**
 * @brief Binds a validated field to one persistent destination column.
 */
struct Column {
    /**
     * @brief Position or color channel, packed color, padding or numeric attribute.
     */
    int                  axis_ = -1, color_ = -1;
    bool                 packed_ = false;
    std::vector<double>* values_ = nullptr;
};

/**
 * @brief Recognizes standard component names, including common PLY color aliases.
 * @param name Case-sensitive field name.
 * @return Color channel index or -1 for another field.
 */
int Channel(std::string_view name) noexcept {
    if (name == "r" || name == "red" || name == "diffuse_red") {
        return 0;
    }
    if (name == "g" || name == "green" || name == "diffuse_green") {
        return 1;
    }
    return name == "b" || name == "blue" || name == "diffuse_blue" ? 2 : -1;
}

/**
 * @brief Resolves field bindings once and reserves storage after payload checks.
 * @param fields Source schema.
 * @param columns One destination per field.
 * @param cloud Output columns.
 * @param count Validated point count.
 * @param ply True for separate PLY color channels.
 * @return True only for a complete and unambiguous schema.
 */
bool Bind(
    std::span<const ScanField> fields,
    std::span<Column>          columns,
    PointCloud&                cloud,
    std::size_t                count,
    bool                       ply) {
    unsigned axes = 0, colors = 0;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto& field  = fields[i];
        const auto  name   = field.name_;
        auto&       column = columns[i];
        if (name == "_" && !ply) {
            continue;
        }
        if (field.count_ != 1) {
            return false;
        }
        if (name == "x" || name == "y" || name == "z") {
            column.axis_    = name[0] - 'x';
            const auto mask = 1u << column.axis_;
            if (axes & mask) {
                return false;
            }
            axes |= mask;
        } else if (!ply && (name == "rgb" || name == "rgba")) {
            if (colors || field.size_ != 4) {
                return false;
            }
            column.packed_ = true;
            colors         = 7;
        } else if (ply && Channel(name) >= 0) {
            column.color_   = Channel(name);
            const auto mask = 1u << column.color_;
            if (colors & mask) {
                return false;
            }
            colors |= mask;
        } else {
            auto [property, inserted] = cloud.attributes_.try_emplace(std::string(name));
            if (!inserted) {
                return false;
            }
            column.values_ = &property->second;
        }
    }
    if (axes != 7 || (colors && colors != 7)) {
        return false;
    }
    cloud.positions_.reserve(count);
    if (colors) {
        cloud.colors_.resize(count);
    }
    for (auto& [name, values] : cloud.attributes_) {
        values.reserve(count);
    }
    return true;
}

/**
 * @brief Decodes packed integer colors and the historical PCD float bit representation.
 * @param field Source scalar declaration.
 * @param token ASCII field, unused for binary.
 * @param p Binary bytes or null for ASCII.
 * @param rgb Destination color channels.
 * @return False for truncated or malformed color data.
 */
bool Packed(
    const ScanField&             field,
    std::string_view             token,
    const char*                  p,
    std::array<std::uint8_t, 3>& rgb) noexcept {
    std::uint32_t bits;
    if (p) {
        bits = ReadValue<std::uint32_t>(p);
    } else {
        double value;
        if (!Number(token, value)) {
            return false;
        }
        if (value >= 0. && value <= std::numeric_limits<std::uint32_t>::max() &&
            std::floor(value) == value) {
            bits = static_cast<std::uint32_t>(value);
        } else if (field.kind_ == 'F') {
            float number;
            if (!Number(token, number)) {
                return false;
            }
            bits = std::bit_cast<std::uint32_t>(number);
        } else {
            return false;
        }
    }
    rgb = {std::uint8_t(bits >> 16), std::uint8_t(bits >> 8), std::uint8_t(bits)};
    return true;
}

/**
 * @brief Reads one row from a text, interleaved or field-major payload.
 * @param bytes Input view, advanced only for text.
 * @param fields Validated byte offsets and types.
 * @param columns Destination bindings.
 * @param cloud Scan candidate.
 * @param encoding Selected payload representation.
 * @param row Zero-based point index.
 * @param count Number of points in a field-major block.
 * @param stride Number of bytes per complete row.
 * @return False for invalid or missing values.
 */
bool Row(
    std::string_view&          bytes,
    std::span<const ScanField> fields,
    std::span<const Column>    columns,
    PointCloud&                cloud,
    std::string_view           encoding,
    std::size_t                row,
    std::size_t                count,
    std::size_t                stride) {
    const bool ascii = encoding == "ascii", planar = encoding == "binary_compressed",
               big = encoding == "binary_big_endian";
    glm::dvec3                  position;
    std::array<std::uint8_t, 3> rgb{};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto&      field  = fields[i];
        const auto&      column = columns[i];
        const char*      p      = nullptr;
        std::string_view token;
        if (ascii) {
            token = Token(bytes);
            if (token.empty()) {
                return false;
            }
        } else {
            const auto offset = planar ? field.offset_ * count + row * field.size_ * field.count_
                                       : row * stride + field.offset_;
            p                 = bytes.data() + offset;
        }
        if (column.packed_) {
            if (!Packed(field, token, p, rgb)) {
                return false;
            }
            continue;
        }
        if (column.axis_ < 0 && column.color_ < 0 && !column.values_) {
            if (ascii) {
                for (std::size_t k = 1; k < field.count_; ++k) {
                    if (Token(bytes).empty()) {
                        return false;
                    }
                }
            }
            continue;
        }
        double value;
        if (!(ascii ? field.Parse(token, value) : field.Decode(p, big, value))) {
            return false;
        }
        if (column.axis_ >= 0) {
            position[column.axis_] = value;
        } else if (column.color_ >= 0) {
            const double factor = field.kind_ == 'F' ? 255.
                                                     : (field.size_ == 1   ? 1.
                                                        : field.size_ == 2 ? 1. / 257.
                                                                           : 1. / 16843009.);
            rgb[column.color_]  = std::uint8_t(std::round(std::clamp(value * factor, 0., 255.)));
        } else {
            column.values_->push_back(value);
        }
    }
    cloud.positions_.push_back(position);
    if (!cloud.colors_.empty()) {
        cloud.colors_[row] = rgb;
    }
    return true;
}
}

/**
 * @brief Validates the full layout before accessing binary data or reserving output.
 * @param bytes Source document.
 * @param format File type.
 * @param cloud Destination staged until the final byte has been validated.
 * @return Whole-document status.
 */
ReadStatus ReadFields(std::string_view bytes, GeometryFormat format, PointCloud& cloud) {
    const bool             ply = format == GeometryFormat::PLY;
    std::vector<ScanField> fields;
    std::size_t            count = 0;
    std::string_view       encoding;
    const auto             status =
        ply ? PlyHeader(bytes, fields, count, encoding) : PcdHeader(bytes, fields, count, encoding);
    if (status != ReadStatus::SUCCESS) {
        return status;
    }
    std::size_t stride = 0, values = 0;
    for (auto& field : fields) {
        field.offset_ = stride;
        stride += field.count_ * field.size_;
        values += field.count_;
    }
    if (!stride || !count || values > kMaxScalars / count || stride > kMaxBytes / count) {
        return ReadStatus::LIMIT;
    }
    std::string storage;
    if (encoding == "ascii") {
        if (bytes.size() < 2 * values * count - 1 || bytes.find('\0') != bytes.npos) {
            return ReadStatus::INVALID;
        }
    } else if (encoding == "binary_compressed") {
        if (!UnpackPcd(bytes, stride * count, storage)) {
            return ReadStatus::INVALID;
        }
        bytes = storage;
    } else if (bytes.size() != stride * count) {
        return ReadStatus::INVALID;
    }
    std::vector<Column> columns(fields.size());
    if (!Bind(fields, columns, cloud, count, ply)) {
        return ReadStatus::UNSUPPORTED;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!Row(bytes, fields, columns, cloud, encoding, i, count, stride)) {
            return ReadStatus::INVALID;
        }
    }
    return encoding == "ascii" && !Trim(bytes).empty() ? ReadStatus::INVALID : ReadStatus::SUCCESS;
}
}

}

/**
 * @file scan-writer.cc
 * @brief Writes little-endian binary PLY and PCD scans in a single owned buffer.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "scan-field.h"

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Appends an unaligned little-endian numeric value.
 * @param output Buffer with preallocated payload capacity.
 * @param value Source scalar.
 */
template <typename T>
void Append(std::string& output, T value) {
    auto bytes = std::bit_cast<std::array<char, sizeof(T)>>(value);
    if constexpr (std::endian::native == std::endian::big) {
        std::reverse(bytes.begin(), bytes.end());
    }
    output.append(bytes.data(), bytes.size());
}

/**
 * @brief Rejects names which collide with built-in channels in the destination.
 * @param name Attribute name.
 * @param ply Selects the PLY schema.
 * @return True for a single visible token with no special meaning.
 */
bool Allowed(std::string_view name, bool ply) noexcept {
    if (name.empty() || name.size() > 128 || name == "x" || name == "y" || name == "z" ||
        !std::ranges::all_of(name, [](unsigned char c) { return c > 32 && c < 127; })) {
        return false;
    }
    if (!ply) {
        return name != "rgb" && name != "rgba" && name != "_";
    }
    return name != "red" && name != "green" && name != "blue" && name != "r" && name != "g" &&
           name != "b" && name != "diffuse_red" && name != "diffuse_green" &&
           name != "diffuse_blue";
}
}

/**
 * @brief Encodes all coordinates and scalar channels as binary64 in source order.
 * @param cloud Cloud with consistent per-property counts.
 * @param format PCD or PLY.
 * @param output Destination exchanged after validation.
 * @return True for a complete, readable and bounded file.
 */
bool WriteFields(const PointCloud& cloud, GeometryFormat format, std::string& output) {
    const bool ply = format == GeometryFormat::PLY, colors = !cloud.colors_.empty();
    const auto count = cloud.positions_.size(), props = cloud.attributes_.size();
    const auto channels = 3 + props + (colors ? (ply ? 3 : 1) : 0);
    const auto stride   = 8 * (3 + props) + (colors ? (ply ? 3 : 4) : 0);
    if (channels > kMaxFields || channels > kMaxScalars / count || stride > kMaxBytes / count) {
        return false;
    }
    std::vector<const double*> attributes;
    attributes.reserve(props);
    std::string bytes = ply ? "ply\nformat binary_little_endian 1.0\nelement vertex " +
                                  std::to_string(count) +
                                  "\nproperty double x\nproperty double y\nproperty double z\n"
                            : "VERSION 0.7\nFIELDS x y z";
    if (colors) {
        bytes += ply ? "property uchar red\nproperty uchar green\nproperty uchar blue\n" : " rgb";
    }
    for (const auto& [name, values] : cloud.attributes_) {
        if (!Allowed(name, ply)) {
            return false;
        }
        bytes += ply ? "property double " + name + "\n" : " " + name;
        attributes.push_back(values.data());
    }
    if (ply) {
        bytes += "end_header\n";
    } else {
        bytes += "\nSIZE 8 8 8";
        if (colors) {
            bytes += " 4";
        }
        for (std::size_t i = 0; i < props; ++i) {
            bytes += " 8";
        }
        bytes += "\nTYPE F F F";
        if (colors) {
            bytes += " U";
        }
        for (std::size_t i = 0; i < props; ++i) {
            bytes += " F";
        }
        bytes += "\nCOUNT";
        for (std::size_t i = 0; i < channels; ++i) {
            bytes += " 1";
        }
        bytes += "\nWIDTH " + std::to_string(count) +
                 "\nHEIGHT 1\nVIEWPOINT 0 0 0 1 0 0 0\nPOINTS " + std::to_string(count) +
                 "\nDATA binary\n";
    }
    if (stride * count > kMaxBytes - bytes.size()) {
        return false;
    }
    bytes.reserve(bytes.size() + stride * count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& point = cloud.positions_[i];
        for (unsigned j = 0; j < 3; ++j) {
            if (!std::isfinite(point[j])) {
                return false;
            }
            Append(bytes, point[j]);
        }
        if (colors) {
            const auto& c = cloud.colors_[i];
            if (ply) {
                bytes.append(reinterpret_cast<const char*>(c.data()), 3);
            } else {
                Append(
                    bytes,
                    (std::uint32_t(c[0]) << 16) | (std::uint32_t(c[1]) << 8) | std::uint32_t(c[2]));
            }
        }
        for (const auto* values : attributes) {
            if (!std::isfinite(values[i])) {
                return false;
            }
            Append(bytes, values[i]);
        }
    }
    output.swap(bytes);
    return true;
}
}

}

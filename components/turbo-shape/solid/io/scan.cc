/**
 * @file scan.cc
 * @brief Converts XYZ, ASC and PTS scans without dropping colors or intensities.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "scan.h"
#include "scan-field.h"
#include "text.h"

#include <algorithm>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
constexpr std::string_view kDelimiters = " \t,;";

/**
 * @brief Consumes numeric columns, allowing the usual scan delimiters.
 * @param line Row with leading whitespace removed.
 * @param row Bounded storage for position, intensity and color.
 * @return Column count, zero if invalid.
 */
unsigned Values(std::string_view line, std::array<double, 7>& row) noexcept {
    unsigned count = 0;
    for (;;) {
        const auto part = Token(line, kDelimiters);
        if (part.empty()) {
            return count;
        }
        if (count == row.size() || !Number(part, row[count])) {
            return 0;
        }
        ++count;
    }
}

/**
 * @brief Requires a consistent row schema and checks an optional PTS count.
 * @param bytes Numeric text with optional comments.
 * @param cloud Output under construction.
 * @return Failure for malformed or ambiguous rows.
 */
ReadStatus ReadText(std::string_view bytes, PointCloud& cloud) {
    std::optional<std::size_t> expected;
    unsigned                   width     = 0;
    std::vector<double>*       intensity = nullptr;
    std::array<double, 7>      row;
    while (!bytes.empty()) {
        const auto line = Line(bytes);
        if (line.empty() || line.starts_with('#') || line.starts_with("//")) {
            continue;
        }
        const auto count = Values(line, row);
        if (count == 1 && !width && !expected) {
            std::size_t size;
            if (!Number(line, size)) {
                return ReadStatus::INVALID;
            }
            if (size > kMaxPoints) {
                return ReadStatus::LIMIT;
            }
            expected = size;
            continue;
        }
        if (!width) {
            if (count != 3 && count != 4 && count != 6 && count != 7) {
                return ReadStatus::INVALID;
            }
            width = count;

            /*
             * A forged point count must not reserve a large buffer for a short file.
             * Text rows require at least one digit and a separator per column.
             */
            const auto capacity = std::min(
                {expected.value_or(65536), 1 + bytes.size() / (2 * width), std::size_t(65536)});
            cloud.positions_.reserve(capacity);
            if (width >= 6) {
                cloud.colors_.reserve(capacity);
            }
            if (width == 4 || width == 7) {
                intensity = &cloud.attributes_["intensity"];
                intensity->reserve(capacity);
            }
        }
        if (count != width || (expected && cloud.positions_.size() >= *expected)) {
            return ReadStatus::INVALID;
        }
        if (cloud.positions_.size() >= kMaxPoints) {
            return ReadStatus::LIMIT;
        }
        if (width >= 6) {
            std::array<std::uint8_t, 3> rgb;
            for (unsigned i = 0; i < 3; ++i) {
                const double v = row[width - 3 + i];
                if (v < 0. || v > 255. || std::floor(v) != v) {
                    return ReadStatus::INVALID;
                }
                rgb[i] = static_cast<std::uint8_t>(v);
            }
            cloud.colors_.push_back(rgb);
        }
        if (intensity) {
            intensity->push_back(row[3]);
        }
        cloud.positions_.emplace_back(row[0], row[1], row[2]);
    }
    if (expected && *expected != cloud.positions_.size()) {
        return ReadStatus::INVALID;
    }
    return width ? ReadStatus::SUCCESS : ReadStatus::EMPTY;
}

/**
 * @brief Identifies text formats with a common numeric row layout.
 * @param format Selected file type.
 * @return True for XYZ, PTS or ASC.
 */
bool Numeric(GeometryFormat format) noexcept {
    return format == GeometryFormat::XYZ || format == GeometryFormat::PTS ||
           format == GeometryFormat::ASC;
}
}

/**
 * @brief Recognizes a count or a numeric row before a text scan.
 * @param bytes Input bytes, borrowed for the duration of detection.
 * @return Detected encoding or AUTO on ambiguity.
 */
GeometryFormat DetectScan(std::string_view bytes) noexcept {
    std::array<double, 7> row;
    while (!bytes.empty()) {
        const auto line = Line(bytes);
        if (line.empty() || line.starts_with('#') || line.starts_with("//")) {
            continue;
        }
        if (line == "ply") {
            return GeometryFormat::PLY;
        }
        auto       tokens = line;
        const auto tag    = Token(tokens);
        if (tag == "FIELDS" || tag == "VERSION") {
            return GeometryFormat::PCD;
        }
        const auto count = Values(line, row);
        if (count == 1) {
            return GeometryFormat::PTS;
        }
        return count >= 3 ? GeometryFormat::XYZ : GeometryFormat::AUTO;
    }
    return GeometryFormat::AUTO;
}

/**
 * @brief Reads scan data using the supplied or inferred encoding.
 * @param bytes Entire file.
 * @param result Candidate including the requested format.
 * @return Final diagnostic.
 */
ReadStatus ReadScan(std::string_view bytes, Geometry& result) {
    if (result.format_ == GeometryFormat::PLY || result.format_ == GeometryFormat::PCD) {
        return ReadFields(bytes, result.format_, result.cloud_);
    }
    if (Numeric(result.format_)) {
        return ReadText(bytes, result.cloud_);
    }
    return ReadStatus::UNSUPPORTED;
}

/**
 * @brief Emits scan rows after checking all column lengths and the format contract.
 * @param cloud Standalone source points.
 * @param format Required encoding.
 * @param output Published only after the last row succeeds.
 * @return False for invalid data, loss of attributes or a size limit.
 */
bool WriteScan(const PointCloud& cloud, GeometryFormat format, std::string& output) {
    const auto count = cloud.positions_.size();
    if (!count || count > kMaxPoints || (!cloud.colors_.empty() && cloud.colors_.size() != count) ||
        cloud.attributes_.size() > kMaxScalars / count) {
        return false;
    }
    for (const auto& [name, values] : cloud.attributes_) {
        if (name.empty() || values.size() != count) {
            return false;
        }
    }
    if (format == GeometryFormat::PLY || format == GeometryFormat::PCD) {
        return WriteFields(cloud, format, output);
    }
    const auto intensity = cloud.attributes_.find("intensity");
    if (!Numeric(format) ||
        cloud.attributes_.size() > std::size_t(intensity != cloud.attributes_.end())) {
        return false;
    }
    Text text;
    if (format == GeometryFormat::PTS) {
        text.Index(count);
        text.Add("\n");
    }
    for (std::size_t i = 0; i < count && text.Valid(); ++i) {
        const auto& p = cloud.positions_[i];
        text.Real(p.x);
        text.Add(" ");
        text.Real(p.y);
        text.Add(" ");
        text.Real(p.z);
        if (intensity != cloud.attributes_.end()) {
            text.Add(" ");
            text.Real(intensity->second[i]);
        }
        if (!cloud.colors_.empty()) {
            for (auto value : cloud.colors_[i]) {
                text.Add(" ");
                text.Index(value);
            }
        }
        text.Add("\n");
    }
    return text.Finish(output);
}
}

}

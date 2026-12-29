/**
 * @file codec.h
 * @brief Shares bounded numeric parsing and the internal geometry readers.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_CODEC_H
#define TS_SOLID_IO_CODEC_H

#include "geometry.h"

#include <charconv>
#include <cmath>
#include <type_traits>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Limits source bytes, records and control data in a single transfer.
 */
constexpr std::size_t kMaxBytes    = 64u << 20;
constexpr std::size_t kMaxRecords  = 1u << 18;
constexpr std::size_t kMaxControls = 1u << 21;

/**
 * @brief Removes ASCII whitespace without altering names or embedded content.
 * @param text Source token.
 * @return A borrowed subrange.
 */
[[nodiscard]] inline std::string_view Trim(std::string_view text) noexcept {
    constexpr std::string_view white = " \r\n\t";
    const auto                 start = text.find_first_not_of(white);
    if (start == text.npos) {
        return {};
    }
    return text.substr(start, text.find_last_not_of(white) - start + 1);
}

/**
 * @brief Parses a finite numeric token without locale-dependent conversions.
 * @param text Complete input token.
 * @param value Destination on success.
 * @return False for invalid characters, range or precision overflow.
 */
template <class T>
[[nodiscard]] inline bool Number(std::string_view text, T& value) noexcept {
    if (text.starts_with('+')) {
        text.remove_prefix(1);
        if (text.starts_with('-')) {
            return false;
        }
    }
    if (text.empty()) {
        return false;
    }
    const auto end    = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
        return false;
    }
    if constexpr (std::is_floating_point_v<T>) {
        return std::isfinite(value);
    }
    return true;
}

/**
 * @brief Looks up an encoding by case-insensitive filename extension.
 * @param path Single input or output filename.
 * @return AUTO if the filename is ambiguous.
 */
[[nodiscard]] GeometryFormat Format(const std::filesystem::path& path);

/**
 * @brief Writes a complete binary buffer through a temporary sibling.
 * @param bytes Validated output.
 * @param path Exact destination filename.
 * @return True when replacement succeeded.
 */
[[nodiscard]] bool Publish(std::string_view bytes, const std::filesystem::path& path);

/**
 * @brief Detects supported binary and textual mesh signatures.
 * @param bytes Complete candidate, including any zero bytes.
 * @return Selected mesh encoding or AUTO.
 */
[[nodiscard]] GeometryFormat DetectMesh(std::string_view bytes) noexcept;

/**
 * @brief Identifies a discrete mesh encoding.
 * @param format Candidate type.
 * @return True if handled by the mesh path.
 */
[[nodiscard]] bool MeshEncoding(GeometryFormat format) noexcept;

/**
 * @brief Validates and publishes mesh data from a complete document.
 * @param bytes Complete source including any binary header.
 * @param result Candidate geometry with selected encoding.
 * @return Whole-file status.
 */
[[nodiscard]] ReadStatus ReadMesh(std::string_view bytes, Geometry& result);

/**
 * @brief Writes a single mesh without implicit conversion of exact geometry.
 * @param mesh Standalone indexed model.
 * @param format Selected mesh encoder.
 * @param output Byte string replaced only on success.
 * @return True if the mesh and all its channels could be written.
 */
[[nodiscard]] bool
WriteMesh(const Base::MeshData& mesh, GeometryFormat format, std::string& output);

/**
 * @brief Reads independent IGES curves and surfaces from fixed-column records.
 * @param bytes Source including the leading spaces of the first record.
 * @param result Private candidate.
 * @return Whole-document status.
 */
[[nodiscard]] ReadStatus ReadIges(std::string_view bytes, Geometry& result);

/**
 * @brief Encodes IGES 126 and 128 spline entities.
 * @param data Source geometry.
 * @param output Buffer replaced on success.
 * @return False on a lossy conversion or size overflow.
 */
[[nodiscard]] bool WriteIges(const Geometry& data, std::string& output);

/**
 * @brief Writes independent spline and analytic entities as STEP Part 21 records.
 * @param data Source geometry.
 * @param output Destination replaced after successful encoding.
 * @return True only when the entire set can be represented.
 */
[[nodiscard]] bool WriteStep(const Geometry& data, std::string& output);

/**
 * @brief Writes exact curves as ASCII DXF splines.
 * @param data Source curves.
 * @param output Destination replaced after successful encoding.
 * @return True only when all curves fit the format and no surfaces would be lost.
 */
[[nodiscard]] bool WriteDxf(const Geometry& data, std::string& output);

/**
 * @brief Reads explicit planar shells and validates the complete set of body roots.
 * @param bytes Entire Part 21 document.
 * @param result Private candidate discarded on any error.
 * @return Whole-document status.
 */
[[nodiscard]] ReadStatus ReadStepBodies(std::string_view bytes, Geometry& result);

/**
 * @brief Encodes exact planar bodies in a common millimeter context.
 * @param bodies Validated snapshots to serialize.
 * @param output Destination replaced only on success.
 * @param sheets Optional independent circular surface models.
 * @param assembly Optional product graph referring to the solid array.
 * @param loose Source of independent curves and surfaces in the same product.
 * @return True for a complete STEP file.
 */
[[nodiscard]] bool WriteStepBodies(
    std::span<const Body>          bodies,
    std::string&                   output,
    std::span<const CircularSheet> sheets   = {},
    const Assembly*                assembly = nullptr,
    const Geometry*                loose    = nullptr);

/**
 * @brief Reads exact STEP spline geometry with references resolved before construction.
 * @param bytes Entire source file.
 * @param result Private candidate.
 * @return Final status.
 */
[[nodiscard]] ReadStatus ReadStep(std::string_view bytes, Geometry& result);

/**
 * @brief Reads ASCII DXF model-space entities.
 * @param bytes Entire source file.
 * @param result Private candidate.
 * @return Final status.
 */
[[nodiscard]] ReadStatus ReadDxf(std::string_view bytes, Geometry& result);
}

}

#endif

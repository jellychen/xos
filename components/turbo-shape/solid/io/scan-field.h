/**
 * @file scan-field.h
 * @brief Describes a validated PLY or PCD numeric field and its on-disk representation.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_SCAN_FIELD_H
#define TS_SOLID_IO_SCAN_FIELD_H

#include "scan.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Limits the schema before allocating storage for any points.
 */
constexpr std::size_t kMaxFields = 256;
constexpr std::size_t kMaxHeader = 1u << 20;

/**
 * @brief Copies an unaligned scalar, reversing bytes for foreign byte order.
 * @param p Address with at least sizeof(T) readable bytes.
 * @param big True for big-endian input.
 * @return Decoded scalar.
 */
template <typename T>
[[nodiscard]] T ReadValue(const char* p, bool big = false) noexcept {
    std::array<char, sizeof(T)> bytes;
    std::memcpy(bytes.data(), p, bytes.size());
    if constexpr (sizeof(T) > 1) {
        if (big != (std::endian::native == std::endian::big)) {
            std::reverse(bytes.begin(), bytes.end());
        }
    }
    return std::bit_cast<T>(bytes);
}

/**
 * @brief A scalar field, possibly repeated contiguously inside one point.
 */
struct ScanField {
    /**
     * @brief Borrowed header name and numeric kind F, U or I.
     */
    std::string_view name_;
    char             kind_ = 'F';

    /**
     * @brief Scalar byte width, multiplicity and offset in an interleaved point.
     */
    std::size_t size_ = 4, count_ = 1, offset_ = 0;

    /**
     * @brief Checks widths before constructing the stride.
     * @return True for integer widths from one to eight bytes, float or double.
     */
    [[nodiscard]] bool Valid() const noexcept {
        return !name_.empty() && name_.size() <= 128 && count_ && count_ <= 4096 &&
               (kind_ == 'F' ? size_ == 4 || size_ == 8
                             : (kind_ == 'U' || kind_ == 'I') &&
                                   (size_ == 1 || size_ == 2 || size_ == 4 || size_ == 8));
    }

    /**
     * @brief Decodes a binary scalar of the selected endianness.
     * @param p Start of a checked field.
     * @param big Byte order flag for PLY.
     * @param value Destination double.
     * @return False for nonfinite coordinates or integers outside exact double precision.
     */
    [[nodiscard]] bool Decode(const char* p, bool big, double& value) const noexcept;

    /**
     * @brief Validates an ASCII value against its declared numeric range.
     * @param token Entire numeric token.
     * @param value Destination double.
     * @return True if finite and representable.
     */
    [[nodiscard]] bool Parse(std::string_view token, double& value) const noexcept;
};

/**
 * @brief Reads a complete PLY or PCD point stream.
 * @param bytes Document including its header.
 * @param format PLY or PCD.
 * @param cloud Candidate data.
 * @return Result of validating all columns and the payload.
 */
[[nodiscard]] ReadStatus
ReadFields(std::string_view bytes, GeometryFormat format, PointCloud& cloud);

/**
 * @brief Parses an uncompressed vertex-only PLY header.
 * @param bytes Consumed through the end of the header.
 * @param fields Numeric property descriptions.
 * @param count Number of vertices.
 * @param encoding ASCII or binary byte order.
 * @return Failure for unsupported mesh elements or property lists.
 */
[[nodiscard]] ReadStatus PlyHeader(
    std::string_view&       bytes,
    std::vector<ScanField>& fields,
    std::size_t&            count,
    std::string_view&       encoding);

/**
 * @brief Parses a PCD field table, point count and encoding.
 * @param bytes Consumed through DATA.
 * @param fields Numeric field descriptions.
 * @param count Number of points.
 * @param encoding ASCII, interleaved binary or LZF.
 * @return Failure for invalid or excessive declarations.
 */
[[nodiscard]] ReadStatus PcdHeader(
    std::string_view&       bytes,
    std::vector<ScanField>& fields,
    std::size_t&            count,
    std::string_view&       encoding);

/**
 * @brief Expands the bounded planar payload of a compressed PCD file.
 * @param bytes Framed LZF block.
 * @param size Exact expanded byte count.
 * @param storage Owned storage for the expanded fields.
 * @return False for truncated, overflowing or incorrectly framed blocks.
 */
[[nodiscard]] bool UnpackPcd(std::string_view bytes, std::size_t size, std::string& storage);

/**
 * @brief Emits a self-contained PCD or PLY scan with double-precision attributes.
 * @param cloud Shape-checked source fields.
 * @param format PLY or PCD.
 * @param output Published file, unchanged on failure.
 * @return Whether all columns are representable.
 */
[[nodiscard]] bool WriteFields(const PointCloud& cloud, GeometryFormat format, std::string& output);
}

}

#endif

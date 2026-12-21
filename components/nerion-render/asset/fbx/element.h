/**
 * @file element.h
 * @brief Common records for binary and ASCII FBX files.
 */

#ifndef NXR_RENDER_ASSET_FBX_ELEMENT_H
#define NXR_RENDER_ASSET_FBX_ELEMENT_H

#include <cstdint>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Scalar, borrowed source content, or a decoded numeric array.
 */
using Value = std::variant<
    std::int64_t,
    double,
    std::string_view,
    std::span<const std::uint8_t>,
    std::vector<std::int64_t>,
    std::vector<double>>;

/**
 * @brief FBX record. String and byte views borrow the original input.
 */
struct Element {
    /**
     * @brief Record name shared by these fields and children.
     */
    std::string_view name_;

    /**
     * @brief Fields in file order, including a packed array on a binary array record.
     */
    std::vector<Value> values_;

    /**
     * @brief Ordered nested records, including possible repeated names.
     */
    std::vector<Element> children_;

    /**
     * @brief Find the first nested record with the supplied name.
     */
    [[nodiscard]] const Element* Find(std::string_view key) const noexcept;

    /**
     * @brief Return a string field, or empty for a missing/non-string field.
     */
    [[nodiscard]] std::string_view String(std::size_t field = 0) const noexcept;

    /**
     * @brief Read an integer field such as an object ID without floating-point conversion.
     */
    [[nodiscard]] std::int64_t Integer(std::size_t field = 0) const;

    /**
     * @brief Read a floating-point or integral field, using fallback for absent fields.
     */
    [[nodiscard]] double Number(std::size_t field = 0, double fallback = 0) const;

    /**
     * @brief Read an array of real values from either FBX encoding.
     */
    [[nodiscard]] std::vector<double> Numbers() const;

    /**
     * @brief Read an array of exact integer values from either FBX encoding.
     */
    [[nodiscard]] std::vector<std::int64_t> Integers() const;
};

/**
 * @brief Parse binary FBX 7.x, with 32-bit offsets before 7500 and 64-bit offsets after.
 */
[[nodiscard]] Element ReadBinary(std::span<const std::uint8_t> bytes);

/**
 * @brief Parse ASCII FBX 7.x while borrowing strings from text.
 */
[[nodiscard]] Element ReadAscii(std::string_view text);

/**
 * @brief Identify the complete binary FBX signature before selecting a parser.
 */
[[nodiscard]] bool IsBinary(std::span<const std::uint8_t> bytes) noexcept;

}  // namespace XOS::Nerion::Detail::fbx
#endif

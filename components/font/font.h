/**
 * @file font.h
 * @brief Loads an immutable font face and extracts reusable, unhinted outlines.
 */

#ifndef XOS_FONT_FONT_H
#define XOS_FONT_FONT_H

#include "extrusion.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

struct stbtt_fontinfo;

namespace XOS::Font {

/**
 * @brief Default model-space em size shared by the direct and interactive APIs.
 */
inline constexpr double kDefaultSize = 12.0;

class Face;

/**
 * @brief Share a read-only face and its backing bytes among independent pipelines.
 */
using FontHandle = std::shared_ptr<const Face>;

/**
 * @brief Owns one face and its backing storage until destruction.
 * @details Use trusted fonts only. Directory checks catch truncated files but stb_truetype
 * does not validate arbitrary glyph programs. Concurrent readers can share a live face.
 */
class Face final {
public:

    /**
     * @brief Load a trusted TrueType or CFF font from a file or collection.
     * @param path Native file path without embedded NUL, borrowed for this call.
     * @param index Zero-based face number, zero for individual fonts.
     * @return Shared face or nullptr on I/O, format or index failure.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] static FontHandle FromFile(
        const std::filesystem::path& path,
        std::uint32_t                index = 0);

    /**
     * @brief Copy trusted font data before opening one face.
     * @param bytes Complete file contents borrowed only for this call.
     * @param index Zero-based face number, zero for individual fonts.
     * @return Shared face or nullptr for an invalid directory or unsupported face.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] static FontHandle FromMemory(
        std::span<const std::uint8_t> bytes,
        std::uint32_t                 index = 0);

    /**
     * @brief Release the parser before its backing bytes.
     */
    ~Face();

    /**
     * @brief Measure horizontal pen advance without constructing curves or triangles.
     * @param text Borrowed UTF-8 line in drawing order, including trailing spaces.
     * @param emSize Positive finite size of one em in model units.
     * @return Advance including pair kerning, zero for empty text, or no value for
     * invalid input, a missing glyph or an unrepresentable advance.
     */
    [[nodiscard]] std::optional<double> GetTextAdvance(
        std::string_view text,
        double           emSize = kDefaultSize) const;

    /**
     * @brief Lay out one UTF-8 line with horizontal advances and pair kerning.
     * @param text Borrowed UTF-8 run in drawing order, without shaping or fallback.
     * @param emSize Positive finite size of one em in model units.
     * @return Independent curves or no value on invalid input, missing glyph or decode failure.
     * Empty text and spaces alone yield a valid empty outline.
     * @throws std::bad_alloc If path storage cannot be allocated.
     * @throws std::length_error If the run exceeds container capacity.
     */
    [[nodiscard]] std::optional<Outline> GetOutline(
        std::string_view text,
        double           emSize = kDefaultSize) const;

    /**
     * @brief Build a planar fill or closed solid directly from a horizontal text run.
     * @param text Borrowed UTF-8 run in drawing order.
     * @param emSize Positive finite em size in model units.
     * @param options Total thickness, rim radius and sampling counts.
     * @return Owned mesh or no value if extraction or extrusion fails.
     * @throws std::bad_alloc If geometry allocation fails.
     * @throws std::length_error If a buffer exceeds container capacity.
     */
    [[nodiscard]] std::optional<Mesh> GetMesh(
        std::string_view text,
        double           emSize  = kDefaultSize,
        const Extrusion& options = {}) const;

private:

    /**
     * @brief Bind parser storage to a permanent copy of the file.
     * @param bytes File buffer transferred by the loader.
     * @throws std::bad_alloc If parser allocation fails.
     */
    explicit Face(std::vector<std::uint8_t>&& bytes);

    /**
     * @brief Resolve the directory and initialize the parser in place.
     * @param bytes Complete file to take over on success.
     * @param index Requested face number.
     * @return Owned face or nullptr on format failure.
     * @throws std::bad_alloc If face allocation fails.
     */
    [[nodiscard]] static FontHandle Open(std::vector<std::uint8_t>&& bytes, std::uint32_t index);

    /**
     * @brief Share glyph lookup, kerning and metrics between measurement and extraction.
     * @param text UTF-8 run borrowed for this call.
     * @param emSize Size in model units per em.
     * @param output Optional initially empty destination, discarded by the caller on failure.
     * @return Final horizontal advance or no value on invalid input or extraction failure.
     * @throws std::bad_alloc If curve allocation fails.
     * @throws std::length_error If the outline exceeds container capacity.
     */
    [[nodiscard]] std::optional<double> Layout(
        std::string_view text,
        double           emSize,
        Outline*         output) const;

    /**
     * @brief Immutable storage referenced by the parser throughout its lifetime.
     */
    const std::vector<std::uint8_t> bytes_;

    /**
     * @brief Private parser state pointing into bytes_.
     */
    std::unique_ptr<stbtt_fontinfo> info_;
};

}

#endif

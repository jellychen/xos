/**
 * @file codec.h
 * @brief Shared checked parsing, geometry storage and per-format operations.
 */

#ifndef TS_SOUP_IO_CODEC_H
#define TS_SOUP_IO_CODEC_H

#include "io.h"
#include "soup/soup.h"
#include "soup/tess/triangulator.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace XOS::TS::Detail::Model {

using Text      = std::string_view;
using Triangles = std::span<const uint32_t>;

/**
 * @brief Rejects a malformed record before any dependent storage access.
 * @param valid Required invariant.
 * @param message Static error text.
 * @throws std::invalid_argument If the invariant failed.
 */
inline void Check(bool valid, const char* message = "Malformed mesh data") {
    if (!valid) {
        throw std::invalid_argument(message);
    }
}

/**
 * @brief Holds independently indexed model data only until all references have been validated.
 */
struct Geometry {
    /**
     * @brief Borrowed limits for the duration of one decode.
     */
    const SoupLoadOptions& limits_;

    /**
     * @brief Packed source positions, optional normals and vertex colors.
     */
    std::vector<glm::vec3> points_, normals_, colors_;

    /**
     * @brief Optional per-corner texture coordinates.
     */
    std::vector<glm::vec2> uv_;

    /**
     * @brief Polygon degrees, concatenated vertex references and loose line endpoints.
     */
    std::vector<uint32_t> sizes_, indices_, lines_;

    /**
     * @brief Adds one finite point, preserving duplicate vertices from indexed files.
     * @param p Point in the decoded model coordinate system.
     * @return Zero-based soup vertex index.
     */
    uint32_t Add(const glm::vec3& p) {
        Check(
            points_.size() < limits_.max_elements_ && std::isfinite(p.x) && std::isfinite(p.y) &&
                std::isfinite(p.z),
            "Invalid or excessive vertices");
        points_.push_back(p);
        return static_cast<uint32_t>(points_.size() - 1);
    }

    /**
     * @brief Appends a triangle after checking the aggregate corner budget.
     * @param a First corner.
     * @param b Second corner.
     * @param c Third corner.
     */
    void Triangle(uint32_t a, uint32_t b, uint32_t c) {
        Check(indices_.size() + 3 <= limits_.max_elements_, "Too many corners");
        indices_.insert(indices_.end(), {a, b, c});
        sizes_.push_back(3);
    }

    /**
     * @brief Copies all validated channels into a standalone soup.
     * @return A new mesh with no borrowed pointers.
     */
    [[nodiscard]] std::shared_ptr<Soup> Finish();
};

/**
 * @brief Consumes the prefix before a delimiter, including its terminator when present.
 * @param text Remaining input.
 * @param separator Delimiter byte.
 * @return Borrowed field without its trailing separator.
 */
inline Text Take(Text& text, char separator) {
    const auto index = text.find(separator);
    const auto field = text.substr(0, index);
    text.remove_prefix(index == Text::npos ? text.size() : index + 1);
    return field;
}

/**
 * @brief Returns a whitespace-delimited field without allocating.
 * @param text Remaining text.
 * @return Borrowed word, empty for exhausted input.
 */
inline Text Word(Text& text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    text.remove_prefix(std::min(start, text.size()));
    const auto token = text.substr(0, text.find_first_of(" \t\r\n"));
    text.remove_prefix(token.size());
    return token;
}

/**
 * @brief Decodes one entire locale-independent numeric field.
 * @param token Borrowed field.
 * @return Parsed finite value of the requested type.
 * @throws std::invalid_argument On invalid syntax, overflow or nonfinite input.
 */
template <class T>
T Number(Text token) {
    if (token.starts_with('+')) {
        token.remove_prefix(1);
        Check(!token.starts_with('-'));
    }
    Check(!token.empty(), "Missing numeric value");
    T          value{};
    const auto end           = token.data() + token.size();
    const auto [last, error] = std::from_chars(token.data(), end, value);
    Check(error == std::errc{} && last == end && std::isfinite(value), "Invalid numeric value");
    return value;
}

/**
 * @brief Reads coordinates in lexical order, independent of function argument evaluation order.
 * @param text Remaining input fields.
 * @return Three finite coordinates.
 */
inline glm::vec3 Vector(Text& text) {
    return {Number<float>(Word(text)), Number<float>(Word(text)), Number<float>(Word(text))};
}

/**
 * @brief Produces shortest round-trip numeric text with a decimal point independent of locale.
 * @param value Scalar or index to encode.
 * @return Decimal representation.
 */
inline std::string Decimal(auto value) {
    char buffer[64];
    const auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    Check(error == std::errc{} && std::isfinite(value), "Invalid output coordinate");
    return {buffer, end};
}

/**
 * @brief Reads an unaligned binary scalar after validating its complete byte range.
 * @param bytes Complete source buffer.
 * @param offset Byte offset into the source.
 * @param big Whether the encoded bytes are big-endian.
 * @return The native scalar value.
 */
template <class T>
T Read(Text bytes, size_t offset, bool big = false) {
    Check(offset <= bytes.size() && sizeof(T) <= bytes.size() - offset, "Truncated binary field");
    std::array<char, sizeof(T)> data;
    std::memcpy(data.data(), bytes.data() + offset, sizeof(T));
    if (big != (std::endian::native == std::endian::big)) {
        std::reverse(data.begin(), data.end());
    }
    return std::bit_cast<T>(data);
}

/**
 * @brief Appends a little-endian scalar without aliasing the output buffer.
 * @param bytes Destination.
 * @param value Native input.
 */
template <class T>
void Put(std::string& bytes, T value) {
    auto data = std::bit_cast<std::array<char, sizeof(T)>>(value);
    if constexpr (std::endian::native == std::endian::big) {
        std::reverse(data.begin(), data.end());
    }
    bytes.append(data.data(), data.size());
}

/**
 * @brief Traverses actual face ranges, including nonpacked soups with optional starts.
 * @param soup Validated input.
 * @param visit Called with the first corner and degree of each polygon.
 */
inline void Faces(const Soup& soup, const auto& visit) {
    const auto starts = soup.FacesVerticesStart().View();
    size_t     offset = 0;
    for (size_t i = 0; i < soup.FacesCount(); ++i) {
        const auto count = soup.FacesVerticesCount()[i];
        Check(count >= 3, "Expected a polygon");
        visit(starts.empty() ? offset : starts[i], count);
        offset += count;
    }
}

/**
 * @brief Decodes Text geometry from a bounded buffer.
 * @param bytes Input borrowed for this call.
 * @param format Selected encoding.
 * @param mesh Unpublished output.
 */
void LoadText(Text bytes, SoupFormat format, Geometry& mesh);

/**
 * @brief Decodes static indexed polygons.
 * @param bytes Borrowed document.
 * @param format Indexed geometry syntax.
 * @param mesh Unpublished destination.
 */
void LoadIndexed(Text bytes, SoupFormat format, Geometry& mesh);

/**
 * @brief Writes an indexed polygon document with no implicit triangulation.
 * @param soup Structurally validated source.
 * @param format Requested syntax.
 * @param bytes Private destination.
 */
void SaveIndexed(const Soup& soup, SoupFormat format, std::string& bytes);

/**
 * @brief Encodes Text geometry.
 * @param soup Structurally validated source.
 * @param format Requested encoding.
 * @param triangles Complete triangle stream for triangle-only formats.
 * @param bytes Private output.
 */
void SaveText(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes);

/**
 * @brief Decodes Stl geometry from a bounded buffer.
 * @param bytes Input borrowed for this call.
 * @param format Selected encoding.
 * @param mesh Unpublished output.
 */
void LoadStl(Text bytes, SoupFormat format, Geometry& mesh);

/**
 * @brief Encodes Stl geometry.
 * @param soup Structurally validated source.
 * @param format Requested encoding.
 * @param triangles Complete triangle stream for triangle-only formats.
 * @param bytes Private output.
 */
void SaveStl(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes);

/**
 * @brief Decodes Ply geometry from a bounded buffer.
 * @param bytes Input borrowed for this call.
 * @param format Selected encoding.
 * @param mesh Unpublished output.
 */
void LoadPly(Text bytes, SoupFormat format, Geometry& mesh);

/**
 * @brief Encodes Ply geometry.
 * @param soup Structurally validated source.
 * @param format Requested encoding.
 * @param triangles Complete triangle stream for triangle-only formats.
 * @param bytes Private output.
 */
void SavePly(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes);

/**
 * @brief Decodes Gltf geometry from a bounded buffer.
 * @param bytes Input borrowed for this call.
 * @param format Selected encoding.
 * @param mesh Unpublished output.
 */
void LoadGltf(Text bytes, SoupFormat format, Geometry& mesh);

/**
 * @brief Encodes Gltf geometry.
 * @param soup Structurally validated source.
 * @param format Requested encoding.
 * @param triangles Complete triangle stream for triangle-only formats.
 * @param bytes Private output.
 */
void SaveGltf(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes);

/**
 * @brief Decodes Manufacturing geometry from a bounded buffer.
 * @param bytes Input borrowed for this call.
 * @param format Selected encoding.
 * @param mesh Unpublished output.
 */
void LoadManufacturing(Text bytes, SoupFormat format, Geometry& mesh);

/**
 * @brief Encodes Manufacturing geometry.
 * @param soup Structurally validated source.
 * @param format Requested encoding.
 * @param triangles Complete triangle stream for triangle-only formats.
 * @param bytes Private output.
 */
void SaveManufacturing(
    const Soup&  soup,
    SoupFormat   format,
    Triangles    triangles,
    std::string& bytes);

/**
 * @brief Decodes Step geometry from a bounded buffer.
 * @param bytes Input borrowed for this call.
 * @param format Selected encoding.
 * @param mesh Unpublished output.
 */
void LoadStep(Text bytes, SoupFormat format, Geometry& mesh);

}

#endif

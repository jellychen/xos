/**
 * @file morton.cc
 * @brief Bounded-memory parallel radix ordering for scattered triangle imports.
 */

#include "morton.h"

#include "parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>
#include <type_traits>
#include <utility>

#include <glm/common.hpp>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Expands one ten-bit coordinate to the low bit of each three-bit group.
 * @param value Quantized position in [0, 1023].
 * @return The coordinate's contribution to a Morton code.
 */
[[nodiscard]] std::uint32_t Spread(std::uint32_t value) noexcept {
    /*
     * Widen groups successively so all three axes can be interleaved without a table.
     */
    value = (value | (value << 16)) & 0x030000ffu;
    value = (value | (value << 8)) & 0x0300f00fu;
    value = (value | (value << 4)) & 0x030c30c3u;
    return (value | (value << 2)) & 0x09249249u;
}

/**
 * @brief Converts a cell triple to one spatially ordered key.
 * @param cell Ten-bit coordinates of the approximate centroid.
 * @param index Source triangle ordinal.
 * @return Morton code in the high word, original ordinal in the low word.
 */
[[nodiscard]] std::uint64_t MakeKey(glm::uvec3 cell, std::size_t index) noexcept {
    const auto code = Spread(cell.x) | (Spread(cell.y) << 1) | (Spread(cell.z) << 2);
    return (std::uint64_t(code) << 32) | index;
}

/**
 * @brief Encodes a shared vertex once for repeated random reads during sorting.
 * @param vertex Position in local units.
 * @param low Minimum referenced position.
 * @param scale Quantization cells per local unit.
 * @return Three contiguous ten-bit coordinates. Unreferenced nonfinite inputs map to zero.
 */
[[nodiscard]] std::uint32_t
EncodeVertex(glm::vec3 vertex, const glm::dvec3& low, double scale) noexcept {
    /*
     * Only referenced positions were validated. Never convert an unused NaN to an integer.
     * Precision here affects order only. The final boxes and corners use the input floats.
     */
    const auto position = (glm::dvec3(vertex) - low) * scale;
    if (!std::isfinite(position.x + position.y + position.z)) {
        return 0;
    }
    const glm::uvec3 cell(glm::clamp(position, 0.0, 1023.0));
    return cell.x | (cell.y << 10) | (cell.z << 20);
}

/**
 * @brief Averages three compact vertices without carrying between their coordinates.
 * @param table Encoded vertex words inside the unpublished payload buffer.
 * @param face Validated index triple.
 * @return Component-wise nearest quantized centroid.
 */
[[nodiscard]] glm::uvec3 Centroid(const std::uint32_t* table, const std::uint32_t* face) noexcept {
    /*
     * Load only four bytes per corner. Integer division by three rounds to the
     * nearest cell after adding one to each nonnegative sum.
     */
    const auto read = [&](std::size_t index) {
        const auto cell = table[index];
        return glm::uvec3(cell & 1023u, (cell >> 10) & 1023u, cell >> 20);
    };
    return (read(face[0]) + read(face[1]) + read(face[2]) + 1u) / 3u;
}

/**
 * @brief Loads a compact field from the byte representation of unpublished storage.
 * @tparam Value Unsigned integer type of the requested field.
 * @param buffer Scratch bytes with room for this index.
 * @param index Zero-based element offset in units of Value.
 * @return Copied field without aliasing a node through an integer pointer.
 */
template <typename Value>
[[nodiscard]] Value Read(std::span<const std::byte> buffer, std::size_t index) noexcept {
    Value result;
    std::memcpy(&result, buffer.data() + index * sizeof(Value), sizeof(Value));
    return result;
}

/**
 * @brief Stores an integer field without starting a new object inside the node array.
 * @tparam Value Unsigned integer field type.
 * @param buffer Writable scratch storage.
 * @param index Offset in elements of Value.
 * @param value Bit pattern to retain until the next radix phase.
 */
template <typename Value>
void Write(std::span<std::byte> buffer, std::size_t index, Value value) noexcept {
    std::memcpy(buffer.data() + index * sizeof(Value), &value, sizeof(Value));
}

/**
 * @brief Produces the same stable permutation with one or several workers.
 * @tparam Stored Keep the retained geometry intact while sorting just its ordinals.
 * @param mesh Borrowed validated geometry.
 * @param low Local lower bound.
 * @param high Local upper bound.
 * @param nodes Unpublished destination nodes, overwritten with sorted keys.
 * @param data Destination geometry array with at least four words per face.
 * @param parallel Allow independent stripes to generate and scatter keys concurrently.
 */
template <bool Stored>
void SortKeys(
    const TriangleInput& mesh,
    glm::vec3            low,
    glm::vec3            high,
    OcclusionNode*       nodes,
    std::uint32_t*       data,
    bool                 parallel) noexcept {
    /*
     * Three ten-bit passes cover the entire key. In a parallel build, give each
     * stripe its own row in unused geometry storage. The serial path needs one
     * stack row even for a mesh too small to store a complete histogram.
     */
    constexpr std::size_t kBins    = 1024;
    constexpr std::size_t kStripes = 32;
    const auto stripes = parallel ? std::clamp<std::size_t>(mesh.count_ / 8192, 1, kStripes) : 1;
    alignas(128) std::uint32_t local[kBins];
    std::span<std::byte>       bins = std::as_writable_bytes(std::span(local));

    /*
     * A nondegenerate triangle guarantees a positive maximum extent.
     */
    const auto       extent = glm::dvec3(high) - glm::dvec3(low);
    const auto       scale  = 1024.0 / std::max({extent.x, extent.y, extent.z});
    const glm::dvec3 minimum(low);

    /*
     * The first two words per face hold the key, the third region holds optional
     * vertex codes and the last holds private histograms. Each parallel stripe
     * covers at least 8192 faces, so its 1024 counters always fit in that region.
     * Byte copies avoid aliasing destination records as 64-bit integers.
     */
    static_assert(std::is_trivially_copyable_v<OcclusionNode>);
    static_assert(sizeof(OcclusionNode) == 16 * sizeof(std::uint64_t));
    const auto bottom = 1 + (mesh.count_ - 1) / 16;
    auto       source = std::as_writable_bytes(std::span(data, 2 * mesh.count_));
    auto       target = std::as_writable_bytes(std::span(nodes, bottom));
    auto       codes  = target.subspan(mesh.count_ * sizeof(std::uint32_t));
    if constexpr (Stored) {
        /*
         * A snapshot occupies the payload behind the ordinal map. Use the two
         * bottom-node words per face for an ordinal stream and stationary codes.
         * Parallel histogram rows fit in the first parent level (>= 2 bytes/face).
         */
        source = target.first(mesh.count_ * sizeof(std::uint32_t));
        target = std::as_writable_bytes(std::span(data, mesh.count_));
        if (stripes > 1) {
            bins = std::as_writable_bytes(std::span(nodes + bottom, 1 + (bottom - 1) / 4));
        }
    } else if (stripes > 1) {
        bins = std::as_writable_bytes(std::span(data + 3 * mesh.count_, mesh.count_));
    }

    /*
     * Densely indexed meshes revisit each vertex many times in scattered order.
     * Use the free tail behind the second key array as a compact lookup table.
     * Sparse and small inputs use direct centroid evaluation to avoid a vertex scan.
     */
    const bool cached = mesh.vertex_count_ <= mesh.count_ && mesh.count_ >= 16384;
    auto*      table  = Stored ? data : data + 2 * mesh.count_;
    if (cached) {
        RunOcclusionJobs<Stored>(stripes, parallel, [&](std::size_t stripe) noexcept {
            const auto first = stripe * mesh.vertex_count_ / stripes;
            const auto last  = (stripe + 1) * mesh.vertex_count_ / stripes;
            for (auto i = first; i < last; ++i) {
                const auto cell = EncodeVertex(mesh.Vertex(i), minimum, scale);
                table[i]        = cell;
            }
        });
    }
    const auto makeKey = [&](std::size_t index) noexcept {
        if (cached) {
            return MakeKey(Centroid(table, mesh.indices_ + 3 * index), index);
        }

        /*
         * Accumulate unquantized corners in double to avoid overflow at float extremes.
         */
        const auto face = mesh.Load(index);
        const auto sum  = glm::dvec3(face.a_) + glm::dvec3(face.b_) + glm::dvec3(face.c_);
        const auto cell = (sum - minimum * 3.0) * (scale / 3.0);
        return MakeKey(glm::uvec3(glm::clamp(cell, 0.0, 1023.0)), index);
    };

    /*
     * On the eager path each moving record carries its own code. For delayed
     * builds only the ordinal travels, leaving the stored input undisturbed.
     */
    using Record       = std::conditional_t<Stored, std::uint32_t, std::uint64_t>;
    const auto digitOf = [&](Record record, unsigned shift) noexcept {
        if constexpr (Stored) {
            return (Read<std::uint32_t>(codes, record) >> shift) & (kBins - 1);
        } else {
            return (record >> (32 + shift)) & (kBins - 1);
        }
    };
    for (unsigned shift = 0; shift < 30; shift += 10) {
        RunOcclusionJobs<Stored>(stripes, parallel, [&](std::size_t stripe) noexcept {
            /*
             * Each stripe owns one row. Fuse initial key generation with the
             * first histogram and keep the stable order of equal spatial codes.
             */
            const auto row = bins.subspan(stripe * sizeof(local), sizeof(local));
            std::memset(row.data(), 0, row.size());
            const auto first = stripe * mesh.count_ / stripes;
            const auto last  = (stripe + 1) * mesh.count_ / stripes;
            for (auto i = first; i < last; ++i) {
                std::size_t digit;
                if (shift == 0) {
                    const auto key = makeKey(i);
                    if constexpr (Stored) {
                        Write(codes, i, static_cast<std::uint32_t>(key >> 32));
                    }
                    Write(source, i, static_cast<Record>(key));
                    digit = (key >> 32) & (kBins - 1);
                } else {
                    digit = digitOf(Read<Record>(source, i), shift);
                }
                Write(row, digit, Read<std::uint32_t>(row, digit) + 1u);
            }
        });

        /*
         * Disjoint output intervals permit parallel scattering without atomics.
         */
        std::uint32_t cursor = 0;
        for (std::size_t digit = 0; digit < kBins; ++digit) {
            for (std::size_t stripe = 0; stripe < stripes; ++stripe) {
                const auto index = stripe * kBins + digit;
                const auto size  = Read<std::uint32_t>(bins, index);
                Write(bins, index, cursor);
                cursor += size;
            }
        }
        RunOcclusionJobs<Stored>(stripes, parallel, [&](std::size_t stripe) noexcept {
            const auto row   = bins.subspan(stripe * sizeof(local), sizeof(local));
            const auto first = stripe * mesh.count_ / stripes;
            const auto last  = (stripe + 1) * mesh.count_ / stripes;
            for (auto i = first; i < last; ++i) {
                const auto record      = Read<Record>(source, i);
                const auto digit       = digitOf(record, shift);
                const auto destination = Read<std::uint32_t>(row, digit);
                Write(row, digit, destination + 1u);
                Write(target, destination, record);
            }
        });
        std::swap(source, target);
    }
}

}

/**
 * @brief Orders borrowed input by moving full keys into uninitialized bottom nodes.
 * @param mesh Validated input arrays.
 * @param low Minimum referenced vertex coordinates.
 * @param high Maximum referenced vertex coordinates.
 * @param nodes Unpublished destination hierarchy.
 * @param data Unpublished geometry storage for scratch keys and counters.
 * @param parallel Allow shared workers to process stripes concurrently.
 */
void SortMorton(
    const TriangleInput& mesh,
    glm::vec3            low,
    glm::vec3            high,
    OcclusionNode*       nodes,
    std::uint32_t*       data,
    bool                 parallel) noexcept {
    SortKeys<false>(mesh, low, high, nodes, data, parallel);
}

/**
 * @brief Orders an owned snapshot using the final hierarchy as scratch space.
 * @param mesh Retained positions and optional index triples.
 * @param low Minimum referenced vertex coordinates.
 * @param high Maximum referenced vertex coordinates.
 * @param nodes Reserved hierarchy storage, still unused by traversal.
 * @param data Original ordinals followed by the in-place face records.
 * @param parallel Allow independent workers to gather and write records.
 */
void SortStored(
    const TriangleInput& mesh,
    glm::vec3            low,
    glm::vec3            high,
    OcclusionNode*       nodes,
    std::uint32_t*       data,
    bool                 parallel) noexcept {
    SortKeys<true>(mesh, low, high, nodes, data, parallel);

    /*
     * The bottom level holds two words per face. Gather those columns completely
     * before overwriting them. Other columns stay intact for the next pass.
     */
    const auto            count   = mesh.count_;
    const auto            scratch = std::as_writable_bytes(std::span(nodes, 1 + (count - 1) / 16));
    const std::size_t     width   = mesh.indices_ ? 3 : 9;
    auto*                 faces   = data + count;
    constexpr std::size_t kChunk  = 4096;
    const auto            chunks  = 1 + (count - 1) / kChunk;
    const auto            copyColumns = [&]<typename Value>(std::size_t column) noexcept {
        RunOcclusionJobs<true>(chunks, parallel, [&](std::size_t chunk) noexcept {
            const auto first = chunk * kChunk;
            const auto end   = std::min(first + kChunk, count);
            for (auto i = first; i < end; ++i) {
                std::memcpy(
                    scratch.data() + i * sizeof(Value),
                    faces + width * data[i] + column,
                    sizeof(Value));
            }
        });
        RunOcclusionJobs<true>(chunks, parallel, [&](std::size_t chunk) noexcept {
            const auto first = chunk * kChunk;
            const auto end   = std::min(first + kChunk, count);
            for (auto i = first; i < end; ++i) {
                std::memcpy(
                    faces + width * i + column, scratch.data() + i * sizeof(Value), sizeof(Value));
            }
        });
    };
    for (std::size_t column = 0; column + 1 < width; column += 2) {
        copyColumns.template operator()<std::uint64_t>(column);
    }
    copyColumns.template operator()<std::uint32_t>(width - 1);
}

}

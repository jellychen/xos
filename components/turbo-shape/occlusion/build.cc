/**
 * @file build.cc
 * @brief Validated, allocation-reusing construction of four-way triangle hierarchies.
 */

#include "occlusion.h"

#include "bounds.h"
#include "lazy.h"
#include "morton.h"
#include "node.h"
#include "parallel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS {
namespace {

using Detail::OcclusionNode;
using Detail::RunOcclusionJobs;
using Detail::TriangleInput;

/**
 * @brief Maximum number of independent validation ranges.
 */
constexpr std::size_t kRanges = 128;

/**
 * @brief Four runs of four triangles share one bottom-level node.
 */
constexpr std::size_t kGroup = 16;

/**
 * @brief One worker's bounds and locality sample, reduced before writing any active data.
 */
struct alignas(64) Survey {
    /**
     * @brief Component-wise minimum of referenced model-space vertices in this range.
     */
    glm::vec3 low_;

    /**
     * @brief Component-wise maximum of referenced model-space vertices in this range.
     */
    glm::vec3 high_;

    /**
     * @brief True only after every face in the range passes index and area validation.
     */
    bool valid_;

    /**
     * @brief True when the locality sample favors retaining the source order.
     */
    bool compact_;
};

/**
 * @brief Computes the number of fixed-width groups without rounding the numerator up.
 * @param count Positive number of records.
 * @param width Positive number of records per group.
 * @return Group count including the final partial group.
 */
[[nodiscard]] constexpr std::size_t Groups(std::size_t count, std::size_t width) noexcept {
    return 1 + (count - 1) / width;
}

/**
 * @brief Counts every level of the compact tree before allocating it.
 * @param count Positive triangle count.
 * @return Exact node count, including the root.
 */
[[nodiscard]] std::size_t NodeCount(std::size_t count) noexcept {
    /*
     * Four leaves of four triangles fit in the first level. Each subsequent
     * level replaces four consecutive nodes with one parent.
     */
    auto level = Groups(count, kGroup);
    auto total = level;
    while (level > 1) {
        level = Groups(level, 4);
        total += level;
    }
    return total;
}

/**
 * @brief Checks capacity before pointer arithmetic or narrowing to a stored face offset.
 * @param count Requested number of triangles.
 * @throws std::length_error For arrays outside the supported address range.
 */
void CheckCapacity(std::size_t count) {
    if (count > std::numeric_limits<std::uint32_t>::max() ||
        count > std::numeric_limits<std::size_t>::max() / (10 * sizeof(std::uint32_t))) {
        throw std::length_error("Occlusion mesh exceeds addressable storage");
    }
}

/**
 * @brief Validates one input range and estimates the locality of a bottom node.
 * @tparam Bounds Accumulate bounds for a locality sample or global quantization.
 * @tparam Retained Skip index checks only for the validated, privately owned topology.
 * @param mesh Borrowed triangle buffers.
 * @param first First source face.
 * @param last Exclusive source face limit.
 * @return Range summary. Invalid indices are rejected before dereferencing any vertex.
 */
template <bool Bounds, bool Retained = false>
[[nodiscard]] Survey
Inspect(const TriangleInput& mesh, std::size_t first, std::size_t last) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    /*
     * A single aligned sample per range bounds the work spent selecting a policy.
     * Repeated vertices and collinear faces have no well-defined geometric normal.
     */
    constexpr float kMax = std::numeric_limits<float>::max();
    Survey          result{glm::vec3(kMax), glm::vec3(-kMax), false, true};
    double          sampleSize = 0;
    for (auto i = first; i < last; ++i) {
        if constexpr (!Retained) {
            const auto* face = mesh.indices_ + 3 * i;
            if (std::max({face[0], face[1], face[2]}) >= mesh.vertex_count_) {
                return result;
            }
        }

        /*
         * Any nonzero projected area certifies a noncollinear triangle. Only
         * edge-on faces need both other components. Finite float inputs cannot
         * overflow the double determinant or its sum with the remaining Z terms.
         */
        const auto       triangle = mesh.Load(i);
        const glm::dvec3 a(triangle.a_);
        const glm::dvec3 b(triangle.b_);
        const glm::dvec3 c(triangle.c_);
        const auto       v    = b - a;
        const auto       w    = c - a;
        const double     area = v.x * w.y - v.y * w.x;
        if (!std::isfinite(area + a.z + b.z + c.z) ||
            (area == 0 && v.y * w.z == v.z * w.y && v.z * w.x == v.x * w.z)) {
            return result;
        }
        if constexpr (!Bounds) {
            continue;
        }
        result.low_ =
            glm::min(result.low_, glm::min(triangle.a_, glm::min(triangle.b_, triangle.c_)));
        result.high_ =
            glm::max(result.high_, glm::max(triangle.a_, glm::max(triangle.b_, triangle.c_)));

        /*
         * Compare a typical face diagonal to the span of its next fifteen neighbors.
         * A long row is useful input order even when it crosses a row boundary occasionally.
         */
        if (i == first) {
            const auto diagonal = glm::dvec3(result.high_) - glm::dvec3(result.low_);
            sampleSize          = glm::dot(diagonal, diagonal);
        } else if (i - first == kGroup - 1) {
            const auto diagonal = glm::dvec3(result.high_) - glm::dvec3(result.low_);
            result.compact_     = glm::dot(diagonal, diagonal) <= 256 * sampleSize;
        }
    }
    result.valid_ = true;
    return result;
}

/**
 * @brief Samples small disjoint regions before deciding whether to compute global bounds.
 * @param mesh Borrowed input buffers with a nonzero face count.
 * @return INPUT for mostly compact neighbors, otherwise MORTON.
 * @throws std::invalid_argument When a sampled index or triangle is invalid.
 */
[[nodiscard]] OcclusionOrder SelectOrder(const TriangleInput& mesh) {
    if (mesh.count_ <= 64) {
        return OcclusionOrder::INPUT;
    }

    /*
     * Every sample checks its indices before gathering positions. Restrict the
     * survey to a few hundred faces regardless of mesh size. Large continuous
     * imports then skip all global bound reductions during full validation.
     */
    constexpr std::size_t kSamples = 32;
    const auto            samples  = std::clamp<std::size_t>(mesh.count_ / 256, 1, kSamples);
    std::size_t           compact  = 0;
    for (std::size_t i = 0; i < samples; ++i) {
        const auto first  = std::size_t(std::uint64_t(i) * mesh.count_ / samples);
        const auto sample = Inspect<true>(mesh, first, first + kGroup);
        if (!sample.valid_) {
            throw std::invalid_argument("Invalid occlusion triangle or vertex index");
        }
        compact += sample.compact_;
    }
    return compact * 2 > samples ? OcclusionOrder::INPUT : OcclusionOrder::MORTON;
}

/**
 * @brief Validates every source face before any active payload is overwritten.
 * @tparam Retained True only for the active index triples during a vertex-only update.
 * @param mesh Borrowed input with a nonzero face count.
 * @param parallel Allow independent range validation.
 * @param bounds Accumulate bounds for Morton quantization only when requested.
 * @return Model bounds when requested, otherwise a successful validation record.
 * @throws std::invalid_argument For invalid indices, nonfinite coordinates or degenerate faces.
 */
template <bool Retained = false>
[[nodiscard]] Survey InspectMesh(const TriangleInput& mesh, bool parallel, bool bounds) {
    /*
     * Each worker takes one or more contiguous regions. Both execution modes
     * use identical cuts and deterministic reductions.
     */
    std::array<Survey, kRanges> ranges;
    const auto                  count = std::clamp<std::size_t>(mesh.count_ / 256, 1, kRanges);
    RunOcclusionJobs(count, parallel && mesh.count_ >= 8192, [&](std::size_t i) noexcept {
        const auto first = std::size_t(std::uint64_t(i) * mesh.count_ / count);
        const auto last  = std::size_t(std::uint64_t(i + 1) * mesh.count_ / count);
        ranges[i]        = bounds ? Inspect<true, Retained>(mesh, first, last)
                                  : Inspect<false, Retained>(mesh, first, last);
    });

    /*
     * Workers report errors in their own records so exceptions stay on the caller.
     */
    auto result = ranges[0];
    for (std::size_t i = 0; i < count; ++i) {
        const auto& range = ranges[i];
        if (!range.valid_) {
            throw std::invalid_argument("Invalid occlusion triangle or vertex index");
        }
        if (bounds) {
            result.low_  = glm::min(result.low_, range.low_);
            result.high_ = glm::max(result.high_, range.high_);
        }
    }
    return result;
}

/**
 * @brief Transposes one child box into the vector lanes of its parent.
 * @param node Destination four-way group.
 * @param lane Child slot in [0, 4).
 * @param low Child minima.
 * @param high Child maxima.
 */
void StoreBounds(OcclusionNode& node, unsigned lane, glm::vec3 low, glm::vec3 high) noexcept {
    /*
     * Keeping sibling coordinates contiguous allows one parallel test per axis.
     */
    for (int axis = 0; axis < 3; ++axis) {
        node.low_[axis][lane]  = low[axis];
        node.high_[axis][lane] = high[axis];
    }
}

/**
 * @brief Saves a local vertex in three words without imposing GLM alignment on the storage.
 * @param words Destination for three consecutive 32-bit coordinate representations.
 * @param position Local vertex, copied exactly including signed zeros.
 */
void StorePosition(std::uint32_t* words, glm::vec3 position) noexcept {
    words[0] = std::bit_cast<std::uint32_t>(position.x);
    words[1] = std::bit_cast<std::uint32_t>(position.y);
    words[2] = std::bit_cast<std::uint32_t>(position.z);
}

/**
 * @brief Packs sixteen faces into four leaf boxes, allowing a partial last group.
 * @tparam Permuted Read the input ordinal from the separate source map.
 * @tparam Indexed Use a shared vertex table instead of saving nine floats per face.
 * @param mesh Validated source positions and index triples.
 * @param first First destination face of this bottom node.
 * @param data Owned geometry words with one ordinal slot per face at the front.
 * @param node Destination bottom node.
 */
template <bool Permuted, bool Indexed>
void Pack(
    const TriangleInput& mesh,
    std::size_t          first,
    std::uint32_t*       data,
    OcclusionNode&       node) noexcept {
    /*
     * Keep the input-order path free of per-face payload stores. Index triples
     * are copied in bulk there, and vertex-only refits retain all triples.
     */
    auto*      faces = data + mesh.count_;
    const auto last  = std::min(first + kGroup, mesh.count_);
    node.first_      = static_cast<std::uint32_t>(first);
    node.mask_       = (1u << Groups(last - first, 4)) - 1;
    node.leaves_     = true;

#if (defined(__ARM_NEON) && defined(__aarch64__)) || defined(__SSE2__) || defined(_M_X64)
    /*
     * A complete indexed group admits fixed-width vector reductions. Keep the
     * scalar loop below for the final partial group and for sparse submissions.
     */
    if constexpr (Indexed) {
        if (last == first + kGroup) {
            Detail::BoundIndexedGroup<Permuted>(mesh, first, data, node);
            return;
        }
    }
#endif

    glm::vec3 low, high;
    for (unsigned lane = 0; lane < 4; ++lane) {
        const auto start = first + lane * 4;
        const auto end   = std::min(start + 4, last);
        for (auto i = start; i < end; ++i) {
            /*
             * For shared meshes keep the ordered indices and copy each vertex once.
             * Sparse inputs instead store just the referenced corners in leaf order.
             */
            const auto id   = Permuted ? data[i] : i;
            const auto face = mesh.Load(id);
            if constexpr (!Indexed) {
                if (mesh.indices_) {
                    StorePosition(faces + 9 * i, face.a_);
                    StorePosition(faces + 9 * i + 3, face.b_);
                    StorePosition(faces + 9 * i + 6, face.c_);
                }
            } else if constexpr (Permuted) {
                std::memcpy(faces + 3 * i, mesh.indices_ + 3 * id, 3 * sizeof(std::uint32_t));
            }

            /*
             * Only real corners enter a box. Empty lanes duplicate the preceding
             * bounds and are excluded by the mask during vectorized traversal.
             */
            const auto minimum = glm::min(face.a_, glm::min(face.b_, face.c_));
            const auto maximum = glm::max(face.a_, glm::max(face.b_, face.c_));
            low                = i == start ? minimum : glm::min(low, minimum);
            high               = i == start ? maximum : glm::max(high, maximum);
        }
        StoreBounds(node, lane, low, high);
    }
}

/**
 * @brief Reduces adjacent child records into one parent with no pointer chasing.
 * @param nodes Shared hierarchy with the complete preceding level already published.
 * @param first Offset of the first child.
 * @param limit Exclusive end of the child level.
 * @param parent Output slot in the next level.
 */
void Merge(
    const OcclusionNode* nodes,
    std::size_t          first,
    std::size_t          limit,
    OcclusionNode&       parent) noexcept {
    /*
     * A partial group duplicates its last box for harmless vector loads.
     */
    parent.first_  = static_cast<std::uint32_t>(first);
    parent.mask_   = (1u << std::min<std::size_t>(limit - first, 4)) - 1;
    parent.leaves_ = false;
    Detail::MergeBounds(nodes, first, limit, parent);
}

/**
 * @brief Bottom nodes per independent tile, a power of four for aligned reduction.
 */
constexpr std::size_t kTile = 256;

/**
 * @brief Builds one tile using its original or previously permuted addressing mode.
 * @tparam Permuted Read and retain a source ordinal for each packed face.
 * @tparam Indexed Store shared vertex references instead of expanded corners.
 * @param mesh Source triangle list.
 * @param first First bottom node in the tile.
 * @param end Exclusive end of the tile including any partial bottom node.
 * @param sort True when bottom nodes still contain sorted keys.
 * @param data Destination geometry array with space for the active representation.
 * @param nodes Writable hierarchy with bottom nodes at offset zero.
 */
template <bool Permuted, bool Indexed>
void PackTile(
    const TriangleInput& mesh,
    std::size_t          first,
    std::size_t          end,
    bool                 sort,
    std::uint32_t*       data,
    OcclusionNode*       nodes) noexcept {
    /*
     * A vertex-only update passes the existing, already permuted indices as input.
     * Materialize other input-order triples with one contiguous transfer per tile.
     */
    if constexpr (Indexed && !Permuted) {
        auto* faces = data + mesh.count_;
        if (faces != mesh.indices_) {
            const auto start = first * kGroup;
            const auto stop  = std::min(end * kGroup, mesh.count_);
            std::memcpy(
                faces + 3 * start,
                mesh.indices_ + 3 * start,
                (stop - start) * 3 * sizeof(std::uint32_t));
        }
    }

    /*
     * A sorted node holds sixteen keys until this worker replaces them with
     * actual bounds. Extract just the low words directly into the final map.
     */
    for (auto i = first; i < end; ++i) {
        const auto start = i * kGroup;
        if constexpr (Permuted) {
            if (sort) {
                const auto  count = std::min(kGroup, mesh.count_ - start);
                const auto* keys  = reinterpret_cast<const std::byte*>(&nodes[i]);
                for (std::size_t j = 0; j < count; ++j) {
                    std::uint64_t key;
                    std::memcpy(&key, keys + j * sizeof(key), sizeof(key));
                    data[start + j] = static_cast<std::uint32_t>(key);
                }
            }
        }
        Pack<Permuted, Indexed>(mesh, start, data, nodes[i]);
    }
}

/**
 * @brief Builds complete four-level subtrees while the freshly packed boxes remain hot.
 * @param mesh Validated geometry, possibly in the retained leaf order.
 * @param order Resolved input, Morton or permuted refit mode.
 * @param data Owned geometry words.
 * @param nodes Preallocated bottom-up level array.
 * @param parallel Enable dynamic tile dispatch.
 * @return Root offset in the hierarchy.
 */
[[nodiscard]] std::uint32_t Assemble(
    const TriangleInput& mesh,
    OcclusionOrder       order,
    std::uint32_t*       data,
    OcclusionNode*       nodes,
    bool                 parallel) noexcept {
    /*
     * A tile of 256 bottom nodes owns all its parents for the next four levels.
     * The final tile can be partial because the beginning of each tile is aligned.
     */
    const auto bottom  = Groups(mesh.count_, kGroup);
    const auto tiles   = Groups(bottom, kTile);
    const bool indexed = mesh.vertex_count_ < 2 * mesh.count_;
    RunOcclusionJobs(tiles, parallel, [&](std::size_t tile) noexcept {
        auto first = tile * kTile;
        auto end   = std::min(first + kTile, bottom);
        if (indexed) {
            /*
             * Partition the vertex table separately so even scattered faces never
             * require atomics or redundant stores of a shared coordinate.
             */
            const auto beginVertex = std::size_t(std::uint64_t(tile) * mesh.vertex_count_ / tiles);
            const auto endVertex =
                std::size_t(std::uint64_t(tile + 1) * mesh.vertex_count_ / tiles);
            if (mesh.vertices_ != data + 4 * mesh.count_) {
                std::memcpy(
                    data + 4 * mesh.count_ + 3 * beginVertex,
                    static_cast<const float*>(mesh.vertices_) + 3 * beginVertex,
                    (endVertex - beginVertex) * 3 * sizeof(float));
            }
            if (order == OcclusionOrder::INPUT) {
                PackTile<false, true>(mesh, first, end, false, data, nodes);
            } else {
                PackTile<true, true>(
                    mesh, first, end, order == OcclusionOrder::MORTON, data, nodes);
            }
        } else if (order == OcclusionOrder::INPUT) {
            PackTile<false, false>(mesh, first, end, false, data, nodes);
        } else {
            PackTile<true, false>(mesh, first, end, order == OcclusionOrder::MORTON, data, nodes);
        }

        /*
         * Offsets follow the global level sizes, but every read belongs to this
         * worker until only one subtree root remains in the tile.
         */
        std::size_t base  = 0;
        auto        level = bottom;
        for (auto width = kTile; width > 1 && level > 1; width /= 4) {
            const auto next = base + level;
            first /= 4;
            end = Groups(end, 4);
            for (auto i = first; i < end; ++i) {
                Merge(nodes, base + 4 * i, next, nodes[next + i]);
            }
            base  = next;
            level = Groups(level, 4);
        }
    });

    /*
     * After the single tile barrier only one node per 4096 triangles remains.
     * Upper levels have little work and the caller can finish without a queue.
     */
    std::size_t base  = 0;
    auto        level = bottom;
    while (level > 1) {
        const auto next = base + level;
        if (level <= tiles) {
            for (std::size_t i = 0; i < Groups(level, 4); ++i) {
                Merge(nodes, base + 4 * i, next, nodes[next + i]);
            }
        }
        base  = next;
        level = Groups(level, 4);
    }
    return static_cast<std::uint32_t>(base);
}

/**
 * @brief Takes ownership directly in the eventual face and vertex ranges without building nodes.
 * @param mesh Validated source arrays in submission order.
 * @param data Geometry capacity with the first word per face reserved for a permutation.
 * @param retainIds Apply a previous permutation during a deferred full refit.
 * @param parallel Allow independent chunks to copy geometry concurrently.
 */
void Snapshot(
    const TriangleInput& mesh,
    std::uint32_t*       data,
    bool                 retainIds,
    bool                 parallel) noexcept {
    /*
     * Keep shared XYZ triples once. An expanded mesh copies just its referenced
     * corners, even if the source exposes a much larger unrelated vertex array.
     */
    constexpr std::size_t kChunk = kGroup * kTile;
    const auto            chunks = Groups(mesh.count_, kChunk);
    auto*                 faces  = data + mesh.count_;
    RunOcclusionJobs(chunks, parallel, [&](std::size_t chunk) noexcept {
        const auto first = chunk * kChunk;
        const auto end   = std::min(first + kChunk, mesh.count_);
        if (mesh.vertex_count_ < 2 * mesh.count_) {
            const auto beginVertex =
                std::size_t(std::uint64_t(chunk) * mesh.vertex_count_ / chunks);
            const auto endVertex =
                std::size_t(std::uint64_t(chunk + 1) * mesh.vertex_count_ / chunks);
            std::memcpy(
                data + 4 * mesh.count_ + 3 * beginVertex,
                static_cast<const float*>(mesh.vertices_) + 3 * beginVertex,
                (endVertex - beginVertex) * 3 * sizeof(float));
            if (mesh.indices_ == faces) {
                return;
            }
            if (!retainIds) {
                std::memcpy(
                    faces + 3 * first,
                    mesh.indices_ + 3 * first,
                    (end - first) * 3 * sizeof(std::uint32_t));
                return;
            }
            for (auto i = first; i < end; ++i) {
                std::memcpy(
                    faces + 3 * i,
                    mesh.indices_ + 3 * std::size_t(data[i]),
                    3 * sizeof(std::uint32_t));
            }
        } else {
            for (auto i = first; i < end; ++i) {
                const auto face = mesh.Load(retainIds ? data[i] : i);
                StorePosition(faces + 9 * i, face.a_);
                StorePosition(faces + 9 * i + 3, face.b_);
                StorePosition(faces + 9 * i + 6, face.c_);
            }
        }
    });
}

}

/**
 * @brief Starts with null buffers and no active root.
 */
Occlusion::Occlusion() noexcept = default;

/**
 * @brief Reserves storage once for a known maximum mesh size.
 * @param capacity Maximum expected triangle count.
 * @throws std::length_error If the capacity exceeds the index range.
 * @throws std::bad_alloc If allocation fails.
 */
Occlusion::Occlusion(std::size_t capacity) {
    CheckCapacity(capacity);
    if (capacity) {
        Reserve(capacity, 10 * capacity, false);
    }
}

/**
 * @brief Places aligned nodes and packed geometry in a single retained allocation.
 * @param count Positive number of faces in the next layout.
 * @param words Required geometry capacity in 32-bit words.
 * @param retainIds Preserve the existing face permutation if growth changes its address.
 * @throws std::length_error If the combined layout exceeds the addressable range.
 * @throws std::bad_alloc If the replacement block cannot be allocated.
 */
void Occlusion::Reserve(std::size_t count, std::size_t words, bool retainIds) {
    /*
     * A node occupies a whole alignment unit. Geometry starts immediately after
     * the last node, and can use every remaining word in a previously larger block.
     */
    const auto required      = NodeCount(count);
    const auto geometryBytes = words * sizeof(std::uint32_t);
    if (required >
        (std::numeric_limits<std::size_t>::max() - geometryBytes) / sizeof(OcclusionNode)) {
        throw std::length_error("Occlusion arena exceeds addressable storage");
    }
    const auto nodeBytes = required * sizeof(OcclusionNode);
    const auto bytes     = nodeBytes + geometryBytes;
    const bool grow      = bytes > arena_.Capacity();
    if (!grow && node_capacity_ == required) {
        return;
    }

    /*
     * A refit keeps the same node count. When it needs more geometry words,
     * preserve the ordinal map before releasing the old allocation. Otherwise a
     * reset can repartition the existing block with no free or allocation.
     */
    Detail::Arena replacement;
    auto&         storage = grow ? replacement : arena_;
    storage.Reserve(bytes);
    storage.Reset();
    auto* nodes = storage.Allocate<OcclusionNode>(required);
    auto* data =
        storage.Allocate<std::uint32_t>((storage.Capacity() - nodeBytes) / sizeof(std::uint32_t));
    if (grow) {
        if (retainIds) {
            std::copy_n(data_, count, data);
        }
        arena_.Swap(replacement);
    }
    nodes_         = nodes;
    data_          = data;
    node_capacity_ = required;
}

/**
 * @brief Returns all owned model storage in one operation.
 */
Occlusion::~Occlusion() = default;

/**
 * @brief Validates and reserves all required buffers before replacing an active hierarchy.
 * @param vertices Borrowed local XYZ triples.
 * @param vertexCount Available vertex records.
 * @param indices Borrowed triangle index triples.
 * @param triangleCount Number of complete faces.
 * @param parallel Enable shared workers on large ranges.
 * @param order Desired spatial permutation.
 * @param mode Defer sorting and building nodes when LAZY is requested.
 * @throws std::invalid_argument For missing or invalid triangles or a refit size mismatch.
 * @throws std::length_error For oversized buffers.
 * @throws std::bad_alloc If the requested capacity cannot be allocated.
 */
void Occlusion::Build(
    const float*         vertices,
    std::size_t          vertexCount,
    const std::uint32_t* indices,
    std::size_t          triangleCount,
    bool                 parallel,
    OcclusionOrder       order,
    OcclusionBuildMode   mode) {
    /*
     * The empty scene retains capacity for the next update. Check all array sizes
     * before multiplying input counts or narrowing offsets to 32 bits.
     */
    if (order == OcclusionOrder::REFIT && (!count_ || triangleCount != count_)) {
        throw std::invalid_argument("Occlusion refit requires the active triangle count");
    }
    if (!triangleCount) {
        count_           = 0;
        shared_vertices_ = 0;
        permuted_        = false;
        order_           = OcclusionOrder::INPUT;
        lazy_            = false;
        built_nodes_.store(0, std::memory_order_relaxed);
        stage_.store(Stage::READY, std::memory_order_release);
        return;
    }
    constexpr auto kMaxBytes = std::numeric_limits<std::size_t>::max();
    CheckCapacity(triangleCount);
    if (vertexCount > kMaxBytes / (3 * sizeof(float))) {
        throw std::length_error("Occlusion input exceeds addressable storage");
    }
    if (!vertices || !indices || !vertexCount) {
        throw std::invalid_argument("Missing occlusion mesh data");
    }

    /*
     * Validation and every potentially throwing allocation precede payload writes.
     * Spare capacity is never initialized just to overwrite it during packing.
     */
    const TriangleInput mesh{vertices, indices, vertexCount, triangleCount};
    if (order == OcclusionOrder::AUTO) {
        order = SelectOrder(mesh);
    }
    const bool sort      = order == OcclusionOrder::MORTON;
    const auto survey    = InspectMesh(mesh, parallel, sort);
    const bool retainIds = order == OcclusionOrder::REFIT && permuted_ &&
                           (!IsBuildPending() || order_ != OcclusionOrder::MORTON);
    const bool indexed = vertexCount < 2 * triangleCount;
    const auto words   = indexed ? 4 * triangleCount + 3 * vertexCount : 10 * triangleCount;
    Reserve(triangleCount, words, retainIds);

    /*
     * Only the final arrays are reserved. A superseding submission can discard
     * this pending tree without performing a single sort or writing any node.
     */
    permuted_        = sort || retainIds;
    shared_vertices_ = indexed ? vertexCount : 0;
    order_           = order;
    count_           = static_cast<std::uint32_t>(triangleCount);
    lazy_            = mode == OcclusionBuildMode::LAZY;
    if (lazy_) {
        built_nodes_.store(0, std::memory_order_relaxed);
        Snapshot(mesh, data_, retainIds, parallel);
        pending_low_      = survey.low_;
        pending_high_     = survey.high_;
        pending_parallel_ = parallel;
        root_             = static_cast<std::uint32_t>(NodeCount(triangleCount) - 1);
        stage_.store(Stage::PENDING, std::memory_order_release);
        return;
    }

    /*
     * Keep the original permutation only for refits of previously sorted meshes.
     * Input order has an implicit identity map, avoiding a write to every ordinal.
     */
    if (sort) {
        Detail::SortMorton(mesh, survey.low_, survey.high_, nodes_, data_, parallel);
    }
    root_ = Assemble(mesh, permuted_ ? order : OcclusionOrder::INPUT, data_, nodes_, parallel);
    built_nodes_.store(root_ + 1, std::memory_order_relaxed);
    stage_.store(Stage::READY, std::memory_order_release);
}

/**
 * @brief Claims a pending mesh and publishes the shared data needed for traversal.
 * @details Readers wait only during first use. All storage and geometry were validated
 * before publication, so a query can complete construction without throwing.
 */
void Occlusion::PrepareRanges() const noexcept {
    auto expected = Stage::PENDING;
    if (!stage_.compare_exchange_strong(expected, Stage::BUILDING, std::memory_order_acq_rel)) {
        if (expected == Stage::BUILDING) {
            stage_.wait(Stage::BUILDING, std::memory_order_acquire);
        }
        return;
    }

    /*
     * Reuse the final geometry directly. A pending Morton build temporarily
     * borrows uninitialized nodes to reorder the retained triples in place.
     */
    const std::size_t   count = count_;
    auto*               faces = data_ + count;
    const TriangleInput mesh{
        shared_vertices_ ? faces + 3 * count : faces,
        shared_vertices_ ? faces : nullptr,
        shared_vertices_ ? shared_vertices_ : 3 * count,
        count};
    if (order_ == OcclusionOrder::MORTON) {
        Detail::SortStored(mesh, pending_low_, pending_high_, nodes_, data_, pending_parallel_);
    }
    const Detail::Geometry geometry(data_, count, shared_vertices_ != 0, permuted_, &built_nodes_);
    Detail::PrepareRoot(nodes_, root_, geometry, count_, pending_parallel_);
    stage_.store(Stage::READY, std::memory_order_release);
    stage_.notify_all();
}

/**
 * @brief Recomputes boxes in leaf order without rereading scattered source indices.
 * @param vertices Updated local XYZ triples, borrowed only until return.
 * @param vertexCount Number of vertex triples in the new buffer.
 * @param parallel Allow shared workers to validate and refresh independent subtrees.
 * @return True after a successful refresh, false without a matching retained topology.
 * @throws std::invalid_argument For a null buffer or an invalid referenced face.
 */
bool Occlusion::RefitVertices(const float* vertices, std::size_t vertexCount, bool parallel) {
    if (!shared_vertices_ || shared_vertices_ != vertexCount) {
        return false;
    }
    if (!vertices) {
        throw std::invalid_argument("Missing occlusion vertex data");
    }

    /*
     * Retained triples already follow leaf order. Read them in place and preserve
     * the original face map for picking and later source-order updates.
     */
    const TriangleInput mesh{vertices, data_ + count_, vertexCount, count_};
    const bool          pending = IsBuildPending();
    const auto          survey =
        InspectMesh<true>(mesh, parallel, pending && order_ == OcclusionOrder::MORTON);
    if (lazy_) {
        /*
         * Replace a pending snapshot without forcing the old positions through
         * an intermediate build or discarding its requested spatial policy.
         */
        Snapshot(mesh, data_, false, parallel);
        pending_low_  = survey.low_;
        pending_high_ = survey.high_;
        if (!pending) {
            order_ = OcclusionOrder::REFIT;
        }
        pending_parallel_ = parallel;
        built_nodes_.store(0, std::memory_order_relaxed);
        stage_.store(Stage::PENDING, std::memory_order_release);
        return true;
    }
    root_  = Assemble(mesh, OcclusionOrder::INPUT, data_, nodes_, parallel);
    order_ = OcclusionOrder::REFIT;
    return true;
}

/**
 * @brief Returns the retained block size regardless of the last active mesh size.
 * @return Bytes reserved for packed geometry and hierarchy records.
 */
std::size_t Occlusion::StorageBytes() const noexcept {
    return arena_.Capacity();
}

}

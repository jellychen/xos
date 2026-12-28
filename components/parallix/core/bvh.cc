/**
 * @file bvh.cc
 * @brief Construct a balanced preorder tree with escape links and bottom-up refitting.
 */

#include "bvh.h"

#include "bvh-layout.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace XOS::Parallix {

namespace {

using namespace Detail;

/**
 * @brief Expand an inclusive box componentwise.
 * @param box Bounds to update.
 * @param other Additional bounds.
 */
void Extend(Bounds& box, const Bounds& other) {
    for (std::size_t axis = 0; axis < 3; ++axis) {
        box[0][axis] = std::min(box[0][axis], other[0][axis]);
        box[1][axis] = std::max(box[1][axis], other[1][axis]);
    }
}

/**
 * @brief Verify all coordinates before modifying a previously usable tree.
 * @param box Proposed lower and upper limits.
 * @throws std::invalid_argument For a reversed or nonfinite interval.
 */
void Check(const Bounds& box) {
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (!std::isfinite(box[0][axis]) || !std::isfinite(box[1][axis]) ||
            box[1][axis] < box[0][axis]) {
            throw std::invalid_argument("BVH needs finite ordered bounds");
        }
    }
}

/**
 * @brief Compute primitive boxes while checking every input vertex.
 * @param triangles Borrowed mesh data.
 * @return One owned box per face.
 * @throws std::invalid_argument For nonfinite vertices.
 */
std::vector<Bounds> FaceBounds(std::span<const Triangle> triangles) {
    /*
     * Preserve input order so a refit updates the same primitive IDs.
     */
    std::vector<Bounds> boxes;
    boxes.reserve(triangles.size());
    for (const auto& triangle : triangles) {
        Bounds box{triangle[0], triangle[0]};
        for (const auto& point : triangle) {
            Check({point, point});
            Extend(box, {point, point});
        }
        boxes.push_back(box);
    }
    return boxes;
}

/**
 * @brief Validate indexed attributes before gathering any triangle.
 * @param points Original positions, including points unused by the topology.
 * @param indices Three vertex IDs per face in winding order.
 * @param velocities Optional velocities, one per vertex.
 * @return Triangles in original face order.
 * @throws std::invalid_argument For malformed topology or attributes.
 * @throws std::length_error For excessive input size.
 */
std::vector<Triangle> Gather(
    std::span<const Point3>        points,
    std::span<const std::uint32_t> indices,
    std::span<const Point3>        velocities) {
    if (indices.size() % 3 || (!velocities.empty() && velocities.size() != points.size())) {
        throw std::invalid_argument("Invalid index or velocity count");
    }
    if (points.size() > UINT32_MAX ||
        indices.size() / 3 > (UINT32_MAX - kHeaderWords) / (2 * kNodeWords + kIndexedFaceWords)) {
        throw std::length_error("Indexed BVH exceeds 32-bit addressing");
    }
    /*
     * Mesh views expose every original vertex, even ones outside the topology.
     * Validate the entire input before touching a live tree.
     */
    for (const auto& point : points) {
        Check({point, point});
    }
    for (const auto& velocity : velocities) {
        Check({velocity, velocity});
    }
    std::vector<Triangle> triangles(indices.size() / 3);
    for (std::size_t i = 0; i < indices.size(); ++i) {
        const auto id = indices[i];
        if (id >= points.size()) {
            throw std::invalid_argument("Mesh vertex index out of range");
        }
        triangles[i / 3][i % 3] = points[id];
    }
    return triangles;
}

/**
 * @brief Preserve original vertex numbering and store each velocity only once.
 * @param output Sized tail of the indexed mesh.
 * @param points Complete position array.
 * @param velocities Optional velocity array of equal length.
 */
void WriteVertices(
    std::span<std::uint32_t> output,
    std::span<const Point3>  points,
    std::span<const Point3>  velocities) noexcept {
    output.front()     = static_cast<std::uint32_t>(points.size());
    std::size_t offset = 1;
    for (auto attributes : {points, velocities}) {
        for (const auto& point : attributes) {
            for (float coordinate : point) {
                output[offset++] = std::bit_cast<std::uint32_t>(coordinate);
            }
        }
    }
}

/**
 * @brief Locate a node by its preorder index.
 * @param index Zero-based index, including the past-the-end position.
 * @return Word offset of its lower corner.
 */
std::size_t Offset(std::size_t index) noexcept {
    return kHeaderWords + kNodeWords * index;
}

/**
 * @brief Find the first payload word in an owned, validated hierarchy.
 * @param words Node array followed by an optional count and sorted group-root pairs.
 * @return Word index of the first triangle or the end of a box hierarchy.
 */
std::size_t Payload(std::span<const std::uint32_t> words) noexcept {
    const auto start = Offset(words[0] & ~kGroupedBvh);
    return words[0] & kGroupedBvh ? start + 1 + 2ull * words[start] : start;
}

/**
 * @brief Reserve a checked number of words and construct skip links recursively.
 * @param boxes Validated primitive boxes.
 * @param mesh True when triangle payloads follow the nodes.
 * @param groups Optional group IDs, one per primitive.
 * @param tail Extra words for original indexed vertex data.
 * @param stride Total geometry and attribute words per primitive.
 * @throws std::invalid_argument For mismatched group counts.
 * @return Owned topology ready for its initial refit.
 * @throws std::length_error For an unaddressable hierarchy.
 */
std::vector<std::uint32_t> Build(
    std::span<const Bounds>       boxes,
    bool                          mesh,
    std::span<const std::int32_t> groups,
    std::uint32_t                 stride,
    std::uint64_t                 tail = 0) {
    /*
     * Full binary trees have twice the leaf count minus one nodes.
     * Bound the count before allocation and before narrowing to shader offsets.
     */
    constexpr auto kMax = std::numeric_limits<std::uint32_t>::max();
    if (!groups.empty() && groups.size() != boxes.size()) {
        throw std::invalid_argument("Expected one group ID per BVH primitive");
    }
    if (boxes.size() > (kMax - kHeaderWords) / (2 * kNodeWords + stride)) {
        throw std::length_error("BVH exceeds 32-bit addressing");
    }
    const auto count = static_cast<std::uint32_t>(boxes.size());
    const auto nodes = count ? 2 * count - 1 : 0;
    if (tail > kMax - kHeaderWords) {
        throw std::length_error("Vertex storage exceeds 32-bit addressing");
    }
    if (!count) {
        return std::vector<std::uint32_t>(kHeaderWords + tail);
    }
    std::vector<std::uint32_t> ids(count);
    std::iota(ids.begin(), ids.end(), 0u);

    /*
     * Sort the bit representations so device-side unsigned binary search
     * handles sparse and negative group IDs without allocating empty groups.
     */
    const auto key = [&](std::uint32_t id) { return static_cast<std::uint32_t>(groups[id]); };
    std::vector<std::uint32_t> starts;
    if (!groups.empty()) {
        std::sort(ids.begin(), ids.end(), [&](auto a, auto b) {
            return key(a) == key(b) ? a < b : key(a) < key(b);
        });
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!i || key(ids[i]) != key(ids[i - 1])) {
                starts.push_back(i);
            }
        }
    }
    const auto directory = Offset(nodes);
    const auto extra     = starts.empty() ? 0ull : 1 + 2ull * starts.size();
    const auto length    = directory + extra + std::uint64_t(count) * stride + tail;
    if (length > kMax) {
        throw std::length_error("BVH group directory exceeds 32-bit addressing");
    }
    std::vector<std::uint32_t> words(length);
    words[0] = nodes | (starts.empty() ? 0u : kGroupedBvh);
    words[1] = mesh ? count : 0;

    /*
     * Use median splits along the largest extent to bound recursion depth.
     * Ties use the original index so identical centroids still split evenly.
     */
    std::uint32_t cursor = 0;
    const auto    split  = [&](auto&& self, std::span<std::uint32_t> range) -> void {
        const auto base = Offset(cursor++);
        if (range.size() == 1) {
            words[base + 7] = range.front() + 1;
        } else {
            auto box = boxes[range.front()];
            for (auto id : range) {
                Extend(box, boxes[id]);
            }
            std::size_t axis = 0;
            for (std::size_t i = 1; i < 3; ++i) {
                if (box[1][axis] - box[0][axis] < box[1][i] - box[0][i]) {
                    axis = i;
                }
            }
            const auto center = [&](std::uint32_t id) {
                return std::midpoint(boxes[id][0][axis], boxes[id][1][axis]);
            };
            const auto half = range.size() / 2;
            std::nth_element(range.begin(), range.begin() + half, range.end(), [&](auto a, auto b) {
                return center(a) == center(b) ? a < b : center(a) < center(b);
            });
            self(self, range.first(half));
            self(self, range.subspan(half));
        }
        words[base + 6] = cursor;
    };
    if (starts.empty()) {
        split(split, ids);
        return words;
    }

    /*
     * Build a balanced top level over groups, then an independent spatial
     * hierarchy per group. Preorder keeps each subtree in one interval.
     */
    words[directory] = static_cast<std::uint32_t>(starts.size());
    starts.push_back(count);
    const auto partition = [&](auto&& self, std::size_t first, std::size_t last) -> void {
        if (last == first + 1) {
            const auto begin                 = starts[first];
            words[directory + 1 + 2 * first] = key(ids[begin]);
            words[directory + 2 + 2 * first] = cursor;
            split(split, std::span(ids).subspan(begin, starts[last] - begin));
            return;
        }
        const auto base = Offset(cursor++);
        const auto mid  = std::midpoint(first, last);
        self(self, first, mid);
        self(self, mid, last);
        words[base + 6] = cursor;
    };
    partition(partition, 0, starts.size() - 1);
    return words;
}

/**
 * @brief Refresh all bounds without rebuilding any links.
 * @param words Previously built hierarchy.
 * @param boxes Leaf boxes indexed by original ID.
 * @param triangles Optional vertex data for mesh queries.
 */
void Update(
    std::span<std::uint32_t>  words,
    std::span<const Bounds>   boxes,
    std::span<const Triangle> triangles) {
    /*
     * A child's escape points to the next sibling. Reverse preorder guarantees
     * that both child boxes are ready before calculating the parent union.
     */
    const auto count = words[0] & ~kGroupedBvh;
    for (auto i = count; i > 0; --i) {
        const auto base = Offset(i - 1);
        const auto id   = words[base + 7];
        for (std::size_t j = 0; j < 6; ++j) {
            if (id) {
                words[base + j] = std::bit_cast<std::uint32_t>(boxes[id - 1][j / 3][j % 3]);
            } else {
                const auto left  = Offset(i);
                const auto right = Offset(words[left + 6]);
                const auto a     = std::bit_cast<float>(words[left + j]);
                const auto b     = std::bit_cast<float>(words[right + j]);
                words[base + j] =
                    std::bit_cast<std::uint32_t>(j < 3 ? std::min(a, b) : std::max(a, b));
            }
        }
    }
    auto offset = Payload(words);
    for (const auto& triangle : triangles) {
        for (const auto& vertex : triangle) {
            for (float coordinate : vertex) {
                words[offset++] = std::bit_cast<std::uint32_t>(coordinate);
            }
        }
    }
}

}

/**
 * @brief Build a tree over axis-aligned boxes in original primitive order.
 * @param boxes Borrowed finite bounds with ordered corners. May be empty.
 * @param groups Optional group IDs in original primitive order.
 * @throws std::invalid_argument For invalid boxes or a mismatched group count.
 * @throws std::length_error For a tree exceeding 32-bit addressing.
 */
Bvh::Bvh(std::span<const Bounds> boxes, std::span<const std::int32_t> groups) {
    for (const auto& box : boxes) {
        Check(box);
    }
    words_ = Build(boxes, false, groups, 0);
    Update(words_, boxes, {});
}

/**
 * @brief Build a mesh tree and retain its triangle data for exact ray tests.
 * @param triangles Borrowed triangles with finite positions. May be empty.
 * @param groups Optional group IDs in original primitive order.
 * @throws std::invalid_argument For invalid vertices or a mismatched group count.
 * @throws std::length_error For a tree exceeding 32-bit addressing.
 */
Bvh::Bvh(std::span<const Triangle> triangles, std::span<const std::int32_t> groups) {
    const auto boxes = FaceBounds(triangles);
    words_           = Build(boxes, true, groups, kFaceWords);
    Update(words_, boxes, triangles);
}

/**
 * @brief Build an indexed mesh, preserving original points, IDs and optional velocities.
 * @param points Original positions, including points unused by the topology.
 * @param indices Three vertex IDs per face in winding order.
 * @param velocities Optional velocities, one per vertex.
 * @param groups Optional group IDs in original primitive order.
 * @throws std::invalid_argument For inconsistent topology or nonfinite coordinates.
 * @throws std::length_error If the packed mesh exceeds word addressing.
 */
Bvh::Bvh(
    std::span<const Point3>        points,
    std::span<const std::uint32_t> indices,
    std::span<const Point3>        velocities,
    std::span<const std::int32_t>  groups) {
    const auto triangles = Gather(points, indices, velocities);
    const auto boxes     = FaceBounds(triangles);
    words_               = Build(
        boxes,
        true,
        groups,
        kIndexedFaceWords,
        VertexWords(static_cast<std::uint32_t>(points.size()), !velocities.empty()));
    Update(words_, boxes, triangles);
    const auto start = Payload(words_) + triangles.size() * kFaceWords;
    std::ranges::copy(indices, words_.begin() + start);
    WriteVertices(std::span(words_).subspan(start + indices.size()), points, velocities);
}

/**
 * @brief Refit an indexed snapshot without changing its topology or attribute layout.
 * @param points Original positions, including points unused by the topology.
 * @param velocities Optional velocities, one per vertex.
 * @throws std::invalid_argument For incompatible positions, velocities or mesh type.
 */
void Bvh::RefitIndexed(std::span<const Point3> points, std::span<const Point3> velocities) {
    if (words_.empty() || points.size() > UINT32_MAX) {
        throw std::invalid_argument("Invalid indexed point array");
    }
    const auto attributes = Payload(words_) + words_[1] * kIndexedFaceWords;
    if (((words_[0] & ~kGroupedBvh) + 1) / 2 != words_[1] || attributes >= words_.size() ||
        words_[attributes] != points.size() ||
        words_.size() != attributes + VertexWords(words_[attributes], !velocities.empty())) {
        throw std::invalid_argument("Indexed refit requires the original attribute layout");
    }
    const auto start     = Payload(words_) + words_[1] * kFaceWords;
    const auto indices   = std::span<const std::uint32_t>(words_).subspan(start, words_[1] * 3);
    const auto triangles = Gather(points, indices, velocities);
    const auto boxes     = FaceBounds(triangles);
    Update(words_, boxes, triangles);
    WriteVertices(std::span(words_).subspan(start + indices.size()), points, velocities);
}

/**
 * @brief Update every bounding box without changing topology or primitive IDs.
 * @param boxes One box per original primitive in input order.
 * @throws std::invalid_argument For an invalid size, primitive kind or box.
 */
void Bvh::Refit(std::span<const Bounds> boxes) {
    if (words_.empty() || words_[1] || words_.size() != Payload(words_) ||
        ((words_[0] & ~kGroupedBvh) + 1) / 2 != boxes.size()) {
        throw std::invalid_argument("Refit must preserve primitive kind and count");
    }
    for (const auto& box : boxes) {
        Check(box);
    }
    Update(words_, boxes, {});
}

/**
 * @brief Update vertices and propagate bounds from leaves to the root.
 * @param triangles One triangle per original primitive in input order.
 * @throws std::invalid_argument For an invalid size, primitive kind or vertex.
 */
void Bvh::Refit(std::span<const Triangle> triangles) {
    if (words_.empty() || words_[1] != triangles.size() ||
        words_.size() != Payload(words_) + words_[1] * kFaceWords ||
        ((words_[0] & ~kGroupedBvh) + 1) / 2 != triangles.size()) {
        throw std::invalid_argument("Refit must preserve primitive kind and count");
    }
    const auto boxes = FaceBounds(triangles);
    Update(words_, boxes, triangles);
}

}  // namespace XOS::Parallix

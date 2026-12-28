/**
 * @file polygon-map.cc
 * @brief Imports polygon rings without swallowing failed faces or triangulating intact polygons.
 */

#include "polygon-map.h"

#include "components.h"
#include "base/math/spatial/aabb/bounds.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <memory>
#include <numeric>
#include <unordered_map>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief One directed side, ordered by its source vertex pair during fan assembly.
 */
struct Side {
    /**
     * @brief Upper source endpoint. The lower endpoint identifies the bucket.
     */
    uint32_t high_;

    /**
     * @brief Outgoing corner slot in the working corner stream.
     */
    uint32_t from_;

    /**
     * @brief Incident polygon used to recover the next corner across the wrap.
     */
    uint32_t face_;
};

/**
 * @brief Checks the bounds of all borrowed buffers before accessing a face corner.
 * @param soup Original buffers.
 * @param map Destination for the start of each texture chart.
 * @param report Receives nonfinite positions.
 * @return True if all polygons can be read without guessing a stride.
 */
bool Layout(const Soup& soup, PolygonMap& map, Report& report) {
    const auto count = soup.VerticesCount(), faces = soup.FacesCount();
    const auto sizes = soup.FacesVerticesCount().View(), starts = soup.FacesVerticesStart().View();
    const auto capacity = soup.FacesIndices().Count();
    const auto optional = [](size_t n, size_t expected) { return !n || n == expected; };
    if (!count || !faces || count >= UINT32_MAX || faces >= UINT32_MAX || capacity >= UINT32_MAX ||
        !soup.LooseEdgesIndices().Empty() || !optional(starts.size(), faces) ||
        !optional(soup.VerticesUv().Count(), count) ||
        !optional(soup.VerticesColor().Count(), count) ||
        !optional(soup.VerticesNormal().Count(), count) ||
        !optional(soup.FacesNormal().Count(), faces)) {
        return false;
    }
    for (uint32_t vertex = 0; vertex < count; ++vertex) {
        const auto p = soup.Vertices()[vertex];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            report.invalid_vertices_.push_back(vertex);
        }
    }

    /*
     * A padded index stream may have a compact UV layer. Padding has no geometric meaning.
     */
    const auto uv       = soup.FacesVerticesUv().Count();
    size_t     previous = 0, total = 0;
    if (uv) {
        map.uv_starts_.reserve(faces);
    }
    for (uint32_t i = 0; i < faces; ++i) {
        const size_t first = starts.empty() ? previous : starts[i];
        if (first < previous || first > capacity || sizes[i] > capacity - first) {
            return false;
        }
        if (uv) {
            map.uv_starts_.push_back(uv == capacity ? first : total);
        }
        previous = first + sizes[i];
        total += sizes[i];
    }
    return report.invalid_vertices_.empty() && (!starts.empty() || total == capacity) &&
           (!uv || uv == total || uv == capacity);
}

/**
 * @brief Compares cyclic rings in either direction using their unique smallest vertex.
 * @param indices Original vertex numbers.
 * @param a First ring of index slots.
 * @param b Second ring of index slots.
 * @return One for matching winding, minus one for reversed winding, zero otherwise.
 */
int MatchRing(
    std::span<const uint32_t> indices,
    std::span<const uint32_t> a,
    std::span<const uint32_t> b) {
    if (a.size() != b.size()) {
        return false;
    }
    const auto   id      = [&](auto slot) { return indices[slot]; };
    const size_t n       = a.size();
    const size_t i       = std::ranges::min_element(a, {}, id) - a.begin();
    const size_t j       = std::ranges::min_element(b, {}, id) - b.begin();
    const bool   forward = id(a[(i + 1) % n]) == id(b[(j + 1) % n]);
    for (size_t k = 0; k < n; ++k) {
        if (id(a[(i + k) % n]) != id(b[(j + (forward ? k : n - k)) % n])) {
            return false;
        }
    }
    return forward ? 1 : -1;
}

/**
 * @brief Removes repeated corner runs and duplicate polygons with exact source identity.
 * @param soup Checked layout.
 * @param map Candidate ring storage.
 * @param report Receives skipped and collapsed source faces.
 * @param slivers Verified strips excluded only from this retry.
 * @return False for invalid indices or a self-pinched polygon requiring a nonlocal choice.
 */
bool Read(const Soup& soup, PolygonMap& map, Report& report, std::span<const uint32_t> slivers) {
    const auto indices = soup.FacesIndices().View(), starts = soup.FacesVerticesStart().View();
    std::vector<uint32_t> stamp(soup.VerticesCount(), UINT32_MAX);

    const auto        capacity = RingCapacity(soup.FacesCount());
    Arena             scratch(capacity * sizeof(uint64_t));
    RingIndex         rings(capacity, UINT64_MAX, scratch.Resource());
    std::vector<Edge> duplicates;
    map.offsets_.reserve(soup.FacesCount() + 1);
    map.corners_.reserve(indices.size());
    map.source_faces_.reserve(soup.FacesCount());
    map.offsets_.push_back(0);
    uint32_t end = 0;
    for (uint32_t face = 0; face < soup.FacesCount(); ++face) {
        const auto begin = map.offsets_.back();
        const auto first = starts.empty() ? end : starts[face];
        end              = first + soup.FacesVerticesCount()[face];
        if (!slivers.empty() && slivers.front() == face) {
            slivers = slivers.subspan(1);
            continue;
        }
        for (auto i = first; i < end; ++i) {
            if (indices[i] >= stamp.size()) {
                return false;
            }
            if (map.corners_.size() == begin || indices[map.corners_.back()] != indices[i]) {
                map.corners_.push_back(i);
            } else {
                report.degenerate_edges_.push_back({indices[i], indices[i]});
            }
        }
        if (map.corners_.size() > begin + 1 &&
            indices[map.corners_[begin]] == indices[map.corners_.back()]) {
            const auto vertex = indices[map.corners_[begin]];
            report.degenerate_edges_.push_back({vertex, vertex});
            map.corners_.pop_back();
        }
        /*
         * Only a repeated id can indicate a retraced spur. Defer the
         * cyclic reduction until a repeat actually appears.
         */
        auto ring = std::span(map.corners_).subspan(begin);
        for (auto slot : ring) {
            const auto vertex = indices[slot];
            if (stamp[vertex] == face) {
                for (auto corner : ring) {
                    stamp[indices[corner]] = UINT32_MAX;
                }
                if (!map.TrimSpurs(indices, begin, face)) {
                    report.unresolved_faces_.push_back(face);
                    return false;
                }
                ring = std::span(map.corners_).subspan(begin);
                for (auto corner : ring) {
                    const auto id = indices[corner];
                    if (stamp[id] == face) {
                        report.unresolved_faces_.push_back(face);
                        return false;
                    }
                    stamp[id] = face;
                }
                break;
            }
            stamp[vertex] = face;
        }
        if (ring.size() < 3 || ring.size() != end - first) {
            report.degenerate_faces_.push_back(face);
            if (ring.size() < 3) {
                map.corners_.resize(begin);
                continue;
            }
        }

        const auto [owner, opposite] = map.IndexRing(indices, map.source_faces_.size(), rings);
        if (owner != map.source_faces_.size()) {
            duplicates.push_back({owner, uint32_t(opposite)});
            report.duplicate_faces_.push_back(face);
            map.corners_.resize(begin);
            continue;
        }
        map.source_faces_.push_back(face);
        map.offsets_.push_back(map.corners_.size());
    }
    if (!duplicates.empty()) {
        RemoveWalls(indices, duplicates, map, report);
    }
    return !map.source_faces_.empty();
}

/**
 * @brief Joins only unambiguous endpoint fans and propagates consistent winding per component.
 * @param soup Original indexed polygons.
 * @param map Cleaned slot ranges.
 * @param fans Disjoint sets of incident corners.
 * @param adjacent One scratch slot per corner, initialized to the missing face sentinel.
 * @param reverse Output per-face reversal flags.
 * @param scale Receives the shortest connected diagonal for operations across parts.
 * @param scales Per-face component diagonals, allocated only for multiple parts.
 * @param report Original boundary and conflicting edge selections.
 * @return False if a component has contradictory orientation constraints.
 */
bool Orient(
    const Soup&          soup,
    const PolygonMap&    map,
    Components&          fans,
    std::span<uint32_t>  adjacent,
    std::vector<int8_t>& reverse,
    double&              scale,
    std::vector<double>& scales,
    Report&              report) {
    /*
     * The lower endpoint is already a dense key. Prefix counts give one
     * contiguous range per vertex. Each record only stores the other endpoint,
     * the outgoing corner and its owner, with no redundant pair or direction.
     */
    const auto indices  = soup.FacesIndices().View();
    const auto id       = [&](uint32_t slot) { return indices[map.corners_[slot]]; };
    const auto eachSide = [&](auto&& visit) {
        for (uint32_t face = 0; face < map.source_faces_.size(); ++face) {
            const auto first = map.offsets_[face], end = map.offsets_[face + 1];
            auto       from = end - 1;
            auto       a    = id(from);
            for (auto to = first; to < end; ++to) {
                const auto b = id(to);
                visit(std::min(a, b), std::max(a, b), from, face);
                from = to;
                a    = b;
            }
        }
    };
    std::vector<uint32_t> offsets(soup.VerticesCount() + 1);
    eachSide([&](uint32_t low, uint32_t, uint32_t, uint32_t) { ++offsets[low]; });
    std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
    auto sides = std::make_unique_for_overwrite<Side[]>(map.corners_.size());
    eachSide([&](uint32_t low, uint32_t high, uint32_t slot, uint32_t face) {
        sides[--offsets[low]] = {high, slot, face};
    });

    /*
     * Traversing vertices in ascending order and sorting each short range
     * reproduces the lexicographic edge order of a full pair sort. The first
     * slot remains the representative regardless of equal-key ordering.
     */
    const auto next = [&](const Side& side) {
        const auto slot = side.from_ + 1;
        return slot == map.offsets_[side.face_ + 1] ? map.offsets_[side.face_] : slot;
    };
    std::vector<bool> change(map.corners_.size());
    for (uint32_t low = 0; low < soup.VerticesCount(); ++low) {
        auto* begin = sides.get() + offsets[low];
        auto* end   = sides.get() + offsets[low + 1];
        std::ranges::sort(begin, end, {}, &Side::high_);
        for (auto* a = begin; a != end;) {
            auto* after = a + 1;
            while (after != end && after->high_ == a->high_) {
                ++after;
            }
            const bool forward = id(a->from_) == low;
            if (after == a + 1) {
                report.open_edges_.push_back(forward ? Edge{low, a->high_} : Edge{a->high_, low});
            } else if (after - a == 2) {
                const auto& b     = a[1];
                const bool  other = id(b.from_) == low;
                const auto  endA = next(*a), endB = next(b);
                fans.Join(forward ? a->from_ : endA, other ? b.from_ : endB);
                fans.Join(forward ? endA : a->from_, other ? endB : b.from_);
                const bool same = forward == other;
                if (same) {
                    report.inconsistent_edges_.push_back({low, a->high_});
                }
                adjacent[a->from_] = b.face_;
                adjacent[b.from_]  = a->face_;
                change[a->from_] = change[b.from_] = same;
            } else {
                report.non_manifold_edges_.push_back({low, a->high_});
            }
            a = after;
        }
    }

    /*
     * Choose the smaller edit set on open patches. The solid audit fixes nested shell signs.
     */
    if (!report.duplicate_faces_.empty()) {
        auto& edges = report.non_manifold_edges_;
        std::ranges::sort(edges);
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    }

    reverse.assign(map.source_faces_.size(), -1);
    std::vector<uint32_t> queue;
    for (uint32_t start = 0; start < reverse.size(); ++start) {
        if (reverse[start] >= 0) {
            continue;
        }
        reverse[start] = 0;
        queue.clear();
        queue.push_back(start);
        XOS::TS::Detail::Bounds component;
        size_t                  flips = 0;
        for (size_t n = 0; n < queue.size(); ++n) {
            const auto faceIndex = queue[n];
            flips += reverse[faceIndex];
            for (auto i = map.offsets_[faceIndex]; i < map.offsets_[faceIndex + 1]; ++i) {
                component.Extend(soup.Vertices()[id(i)]);
                const auto neighbor = adjacent[i];
                if (neighbor == UINT32_MAX) {
                    continue;
                }
                const int8_t sign = reverse[faceIndex] ^ change[i];
                if (reverse[neighbor] < 0) {
                    reverse[neighbor] = sign;
                    queue.push_back(neighbor);
                } else if (reverse[neighbor] != sign) {
                    return false;
                }
            }
        }
        /*
         * A single connected mesh needs no auxiliary buffer. When a second
         * component appears, assign the previous scale to the first queue.
         */
        const double diagonal = glm::length(component.high_ - component.low_);
        if (!start) {
            scale = diagonal;
        } else {
            if (scales.empty()) {
                scales.resize(reverse.size(), scale);
            }
            for (auto face : queue) {
                scales[face] = diagonal;
            }
            scale = std::min(scale, diagonal);
        }
        if (flips > queue.size() / 2) {
            for (auto faceIndex : queue) {
                reverse[faceIndex] ^= 1;
            }
        }
    }
    return true;
}

/**
 * @brief Assigns a separate vertex to every disconnected fan without moving any position.
 * @param soup Original vertex buffers.
 * @param map Destination of the vertex ancestry table.
 * @param fans Corner components.
 * @param ids Output vertex for every slot.
 * @param report Receives pinched and unused vertex numbers.
 */
void Number(
    const Soup&            soup,
    PolygonMap&            map,
    Components&            fans,
    std::vector<uint32_t>& ids,
    Report&                report) {
    std::vector<uint32_t> first(soup.VerticesCount(), UINT32_MAX);
    const auto            source = [&](uint32_t i) { return soup.FacesIndices()[map.corners_[i]]; };
    for (uint32_t i = 0; i < ids.size(); ++i) {
        auto& slot = first[source(i)];
        if (slot == UINT32_MAX) {
            slot = i;
        }
    }
    map.source_vertices_.reserve(first.size());
    for (uint32_t vertex = 0; vertex < first.size(); ++vertex) {
        if (first[vertex] == UINT32_MAX) {
            report.isolated_vertices_.push_back(vertex);
        } else {
            ids[first[vertex]] = map.source_vertices_.size();
            map.source_vertices_.push_back(vertex);
        }
    }
    std::vector<bool> split(first.size());
    for (uint32_t i = 0; i < ids.size(); ++i) {
        const auto root = fans.Find(i);
        if (root != i) {
            ids[i] = ids[root];
        } else if (ids[i] == UINT32_MAX) {
            const auto vertex = source(i);
            if (!split[vertex]) {
                report.non_manifold_vertices_.push_back(vertex);

                split[vertex] = true;
            }
            ids[i] = map.source_vertices_.size();

            map.source_vertices_.push_back(vertex);
        }
    }
}

}

/**
 * @brief Bounds the load on the phase-local linear probing table.
 * @param count Maximum number of rings, bounded by the validated corner count.
 * @return A power of two with room for at least one absent entry.
 */
size_t RingCapacity(size_t count) noexcept {
    return std::bit_ceil(count + count / 2 + 1);
}

/**
 * @brief Matches the current source ring independently of start corner and direction.
 * @param indices Immutable source vertex numbers.
 * @param face Current ring before cyclic duplicate removal.
 * @param index Earlier original ring owners grouped by vertex set.
 * @return First matching ring and whether winding is reversed, or the new ring and false.
 */
std::pair<uint32_t, bool>
PolygonMap::IndexRing(std::span<const uint32_t> indices, uint32_t face, RingIndex& index) const {
    /*
     * The importer has not closed the current ring yet. The triangulation
     * prepass already knows all offsets, including the end of this ring.
     */
    const auto last = face + 1 < offsets_.size() ? offsets_[face + 1] : corners_.size();
    const auto ring = std::span(corners_).subspan(offsets_[face], last - offsets_[face]);
    uint64_t   key  = 0;
    for (auto slot : ring) {
        const uint64_t hash = (uint64_t(indices[slot]) + 1) * 0x9e3779b97f4a7c15ULL;
        key += hash ^ (hash >> 31);
    }

    /*
     * Store the face and a hash prefix together. A matching prefix only
     * invites an exact cyclic comparison, including reversed winding.
     * Face ids are below UINT32_MAX, so the all-ones slot stays reserved.
     */
    key               = (key ^ (key >> 32)) * 0xd6e8feb86659fd93ULL;
    const auto mask   = index.size() - 1;
    auto       slot   = (key ^ (key >> 32)) & mask;
    const auto prefix = key & 0xffffffff00000000ULL;
    for (; index[slot] != UINT64_MAX; slot = (slot + 1) & mask) {
        if ((index[slot] & 0xffffffff00000000ULL) != prefix) {
            continue;
        }
        const auto owner    = static_cast<uint32_t>(index[slot]);
        const auto offset   = offsets_[owner];
        const auto original = std::span(corners_).subspan(offset, offsets_[owner + 1] - offset);
        const int  winding  = MatchRing(indices, ring, original);
        if (winding != 0) {
            return {owner, winding < 0};
        }
    }

    index[slot] = prefix | face;
    return {face, false};
}

/**
 * @brief Reduces consecutive inverse steps while retaining the surviving physical slots.
 * @param indices Corner-to-vertex ids in original numbering.
 * @param begin Start of this ring in the imported corner list.
 * @param face Original face whose first chart slot may advance.
 * @return Number of removed corners, including nested and seam-crossing retraces.
 */
size_t PolygonMap::TrimSpurs(std::span<const uint32_t> indices, size_t begin, uint32_t face) {
    /*
     * Write a stack over the last ring. A traversal a-b-a has zero
     * signed contribution even for a warped polygon. Larger pinched
     * loops are left for explicit rejection by the caller.
     */
    const auto oldEnd = corners_.size();
    if (oldEnd - begin < 3) {
        return 0;
    }
    const auto firstSlot = corners_[begin];
    const auto id        = [&](size_t i) { return indices[corners_[i]]; };
    auto       end       = begin;
    for (size_t i = begin; i < oldEnd; ++i) {
        if (end >= begin + 2 && id(end - 2) == id(i)) {
            --end;
        } else {
            corners_[end++] = corners_[i];
        }
    }

    /*
     * A cyclic retrace can straddle the seam. Shift the chart origin
     * with its physical corner when the old first vertex disappears.
     */
    auto first = begin;
    while (end - first >= 3) {
        if (id(first) == id(end - 1)) {
            --end;
        } else if (id(first) == id(end - 2)) {
            end -= 2;
        } else if (id(first + 1) == id(end - 1)) {
            ++first;
            --end;
        } else {
            break;
        }
    }
    if (first != begin) {
        if (!uv_starts_.empty()) {
            uv_starts_[face] += corners_[first] - firstSlot;
        }
        std::move(corners_.begin() + first, corners_.begin() + end, corners_.begin() + begin);
        end -= first - begin;
    }
    corners_.resize(end);
    return oldEnd - end;
}

/**
 * @brief Validates original geometry buffers independently of the repair order.
 * @param soup Unedited input.
 * @return True if source ranges are safe to read.
 */
bool PolygonMap::ReadLayout(const Soup& soup) {
    Report diagnostics;
    return Layout(soup, *this, diagnostics);
}

/**
 * @brief Retrieves a local threshold without assigning a large part's tolerance to a cut.
 * @param vertex Working vertex id.
 * @return Effective length in model units.
 */
double PolygonMap::Length(uint32_t vertex) const noexcept {
    return vertex < lengths_.size() ? lengths_[vertex] : length_;
}

/**
 * @brief Imports each ring exactly once and verifies the working face order.
 * @param soup Immutable source buffers.
 * @param report Original defects before normalization.
 * @param options Model-space length and area thresholds.
 * @param slivers Redundant source strips omitted on a certified retry.
 * @return False when the input cannot be represented safely.
 */
bool PolygonMap::Build(
    const Soup&               soup,
    Report&                   report,
    const Options&            options,
    std::span<const uint32_t> slivers) {
    if (!Layout(soup, *this, report) || !Read(soup, *this, report, slivers)) {
        return false;
    }
    report.valid_               = true;
    double                scale = 0;
    std::vector<double>   scales;
    std::vector<int8_t>   reverse;
    std::vector<uint32_t> ids(corners_.size(), UINT32_MAX);
    {
        Components fans(corners_.size());
        if (!Orient(soup, *this, fans, ids, reverse, scale, scales, report)) {
            return false;
        }

        /*
         * Orientation no longer needs its per-corner adjacent face. Reuse those
         * same slots for vertex numbers after restoring the unassigned sentinel.
         */
        std::ranges::fill(ids, UINT32_MAX);
        Number(soup, *this, fans, ids, report);
    }

    report.details_.flipped_faces_ = std::ranges::count(reverse, 1);
    report.details_.split_vertices_ =
        source_vertices_.size() + report.isolated_vertices_.size() - soup.VerticesCount();
    report.details_.removed_faces_ = soup.FacesCount() - source_faces_.size();

    points_.reserve(source_vertices_.size());
    for (auto vertex : source_vertices_) {
        points_.push_back(soup.Vertices()[vertex]);
    }
    length_ = std::max(options.minimum_length_, options.relative_tolerance_ * scale);
    area_   = std::max(options.minimum_area_, .5 * length_ * length_);
    if (!scales.empty()) {
        lengths_.resize(points_.size());
        for (size_t face = 0; face < scales.size(); ++face) {
            const auto limit =
                std::max(options.minimum_length_, options.relative_tolerance_ * scales[face]);
            for (auto slot = offsets_[face]; slot < offsets_[face + 1]; ++slot) {
                lengths_[ids[slot]] = limit;
            }
        }
    }

    /*
     * Reserve all imported corners in one arena page. The order and winding of
     * every ring still follow the fan assignment above.
     */
    auto* storage = rings_.emplace(ids.size() * sizeof(uint32_t)).Resource();

    /*
     * An open model usually appends a small number of caps. Reserving room now
     * avoids doubling all polygon headers when just one hole is closed.
     */
    const auto capBudget = std::min(report.open_edges_.size() / 3, source_faces_.size() / 8 + 1);
    polygons_.reserve(source_faces_.size() + capBudget);
    for (uint32_t faceIndex = 0; faceIndex < source_faces_.size(); ++faceIndex) {
        const auto begin = offsets_[faceIndex], end = offsets_[faceIndex + 1];
        if (reverse[faceIndex]) {
            std::reverse(ids.begin() + begin + 1, ids.begin() + end);
        }
        polygons_.push_back({faceIndex, Ring(ids.begin() + begin, ids.begin() + end, storage)});
    }
    return true;
}

}

/**
 * @file csg.cc
 * @brief Boolean boundary evaluation using finite face intersections and edge-side classification.
 */

#include "csg.h"

#include "combine.h"
#include "csg-polygon.h"
#include "face-arrangement.h"
#include "contour-assembler.h"
#include "uncut-regions.h"
#include "tessellation/interior-diagonal.h"

#include <bit>
#include <cmath>
#include <limits>

namespace XOS::TS {
namespace {
using namespace Detail;
using Vec = glm::dvec3;

/**
 * @brief Bounds the complete input, including disconnected shells.
 * @param mesh Read-only surface mesh.
 * @return Axis-aligned world bounds.
 */
Bounds Measure(const Boundary& mesh) {
    Bounds box;
    for (const auto& point : mesh.points_) {
        box.Extend(point);
    }

    return box;
}

/**
 * @brief Appends a disjoint shell with an index offset and optional ownership.
 * @param topology Active link paths shared by the disjoint shells.
 * @param target Target of the operation.
 * @param source Source geometry or buffer.
 * @param operand Input index for the copied faces.
 * @param origins Optional output face lineage.
 * @throws std::length_error CSG vertex capacity exceeded.
 */
void Append(
    ContourAssembler&           topology,
    Boundary&                   target,
    const Boundary&             source,
    size_t                      operand,
    std::vector<BooleanOrigin>* origins) {
    const auto base = target.points_.size();
    if (base + source.points_.size() > std::numeric_limits<int>::max()) {
        throw std::length_error("CSG vertex capacity exceeded");
    }
    target.points_.insert(target.points_.end(), source.points_.begin(), source.points_.end());
    for (size_t f = 0; f < source.Count(); ++f) {
        for (int i : source.Loop(f)) {
            target.corners_.push_back(static_cast<int>(base + i));
        }
        topology.AddFace(target);
        if (origins) {
            origins->push_back({operand, f, false});
        }
    }
}

/**
 * @brief Evaluates the current representation at the requested input.
 * @param op Operation to perform.
 * @param a First operand.
 * @param b Second operand.
 * @return True if the requested operation succeeds.
 * @throws std::invalid_argument Unknown solid operation.
 */
bool Evaluate(Boolean op, bool a, bool b) {
    switch (op) {
    case Boolean::UNION:        return a || b;
    case Boolean::INTERSECTION: return a && b;
    case Boolean::A_NOT_B:      return a && !b;
    case Boolean::B_NOT_A:      return b && !a;
    case Boolean::XOR:          return a != b;
    }

    throw std::invalid_argument("Unknown solid operation");
}

/**
 * @brief Welds only coincident endpoints. Quantized cells are an index, never output coordinates.
 */
class Collector {
public:

    /**
     * @brief Anchors the weld grid at the lower corner of the combined bounds.
     * @param topology Side pairing and vertex links shared by both inputs.
     * @param result Destination for the result.
     * @param origin Origin in model coordinates.
     * @param eps Maximum distance for welding coincident endpoints.
     * @param estimate Expected vertex count used to size contiguous weld buckets.
     */
    Collector(ContourAssembler& topology, Boundary& result, Vec origin, double eps, size_t estimate)
        : topology_(topology),
          result_(result),
          origin_(origin),
          eps_(eps),
          heads_(std::bit_ceil(std::max<size_t>(16, estimate)), -1) {
        next_.reserve(estimate);
        result_.points_.reserve(estimate);
    }

    /**
     * @brief Counts loops already owned by the assembled boundary.
     * @return Face count after all corner constraints for the current fragment.
     */
    size_t Count() const noexcept {
        return result_.Count();
    }

    /**
     * @brief Welds clipped coordinates and emits a surviving fragment.
     * @param ring Polygon coordinates before winding correction.
     * @param contacts Tangent points owned by the retained polygon interior.
     * @param reverse Reverse orientation when subtracting a wall.
     * @return True if welding left enough corners to emit a face.
     */
    bool Add(std::span<const Vec> ring, bool reverse, std::span<const Vec> contacts) {
        for (const auto& point : contacts) {
            topology_.ClaimInterior(Index(point));
        }
        return AppendLoop(ring, reverse, [&](const Vec& p) { return Index(p); });
    }

    /**
     * @brief Welds each retained input vertex once, even on a high-valence fan.
     * @param source Operand owning the original indices.
     * @param ring Original polygon in source order.
     * @param reverse Reverse winding for removed material.
     * @param slots Cached output vertex indices, local to one operand.
     * @return True when at least three distinct corners remain.
     */
    bool
    Retain(const FaceIndex& source, std::span<const int> ring, bool reverse, std::span<int> slots) {
        return AppendLoop(ring, reverse, [&](int vertex) {
            auto& id = slots[vertex];
            if (id < 0) {
                id = Index(source.Point(vertex));
            }
            return id;
        });
    }

private:

    /**
     * @brief Emits one polygon, dropping collapsed consecutive edges after welding.
     * @param ring Input indices or intersection coordinates.
     * @param reverse Required winding change.
     * @param lookup Resolves a source corner to a welded index.
     * @return True for a retained boundary loop.
     */
    template <class Corner>
    bool AppendLoop(std::span<const Corner> ring, bool reverse, const auto& lookup) {
        const auto begin = result_.corners_.size();
        for (const auto& point : ring) {
            const int id = lookup(point);
            if (result_.corners_.size() == begin || result_.corners_.back() != id) {
                result_.corners_.push_back(id);
            }
        }
        auto& ids = result_.corners_;
        if (ids.size() > begin + 1 && ids.back() == ids[begin]) {
            ids.pop_back();
        }
        if (ids.size() < begin + 3) {
            ids.resize(begin);
            return false;
        }
        if (reverse) {
            std::reverse(ids.begin() + begin, ids.end());
        }
        /*
         * A nearly straight corner can become a zero-altitude ear when
         * exported to float. Give it an interior spoke before either
         * subring is emitted. Keep all original boundary segments.
         */
        std::vector<std::vector<int>> pending;
        for (;;) {
            const auto start = result_.offsets_.back();
            while (ids.size() - start > 3 && RouteFlatCorners(start, pending)) {
                /*
                 * Each split shortens both uncommitted ranges.
                 */
            }
            topology_.AddFace(result_);
            if (pending.empty()) {
                break;
            }
            ids.insert(ids.end(), pending.back().begin(), pending.back().end());
            pending.pop_back();
        }
        return true;
    }

    /**
     * @brief Anchors an unstable clipped corner to a visible nonadjacent vertex.
     * @param begin Offset of the first uncommitted corner.
     * @param pending Second subrings awaiting their own chord decisions.
     * @return True if one constraining chord split this disk.
     * @details Only a near-collinear, forward-moving triple needs a spoke. Maximize the
     * smaller angle at both endpoints so the new edge cannot itself cut a thin ear.
     */
    bool RouteFlatCorners(size_t begin, std::vector<std::vector<int>>& pending) {
        auto&      ids   = result_.corners_;
        const auto point = [&](size_t i) {
            return glm::dvec3(glm::vec3(result_.points_[ids[begin + i]]));
        };
        const size_t n = ids.size() - begin;
        for (size_t i = 0; i < n; ++i) {
            const auto   p      = point(i);
            const auto   before = p - point((i + n - 1) % n), after = point((i + 1) % n) - p;
            const auto   cross   = glm::cross(before, after);
            const double squared = glm::dot(cross, cross);
            if (!(squared > 0) || glm::dot(before, after) <= 0 ||
                squared > 1e-6 * glm::dot(before, before) * glm::dot(after, after)) {
                continue;
            }

            /*
             * Choose a chord in the input disk, before any halfedge is
             * assigned. Neighbours receive the same welded intersection ID.
             */
            std::vector<Vec> ring;
            ring.reserve(n);
            for (size_t j = 0; j < n; ++j) {
                ring.push_back(point(j));
            }
            size_t best    = i;
            double quality = squared / (glm::dot(before, before) * glm::dot(after, after));
            for (size_t step = 2; step + 1 < n; ++step) {
                const size_t j      = (i + step) % n;
                const auto   chord  = ring[j] - p;
                const double length = glm::dot(chord, chord);
                if (!(length > 0)) {
                    continue;
                }
                double score = 1;
                for (auto tangent :
                     {before,
                      after,
                      ring[j] - ring[(j + n - 1) % n],
                      ring[(j + 1) % n] - ring[j]}) {
                    const auto area = glm::cross(tangent, chord);
                    score           = std::min(
                        score, glm::dot(area, area) / (length * glm::dot(tangent, tangent)));
                }
                if (score > quality && InteriorDiagonal(ring, i, j)) {
                    best    = j;
                    quality = score;
                }
            }
            if (best == i) {
                continue;
            }
            const auto       lo = std::min(i, best), hi = std::max(i, best);
            std::vector<int> other(ids.begin() + begin + hi, ids.end());
            other.insert(other.end(), ids.begin() + begin, ids.begin() + begin + lo + 1);
            ids.resize(begin + hi + 1);
            ids.erase(ids.begin() + begin, ids.begin() + begin + lo);
            pending.push_back(std::move(other));
            return true;
        }
        return false;
    }

    /**
     * @brief Searches neighboring weld cells before allocating a point.
     * @param point Point in model coordinates.
     * @return Zero-based index in the owning container.
     * @throws std::length_error CSG index overflow.
     */
    int Index(const Vec& point) {
        const Vec  p      = (point - origin_) / (eps_ * 8.0);
        const auto bucket = [&](int64_t x, int64_t y, int64_t z) {
            const uint64_t hash = uint64_t(x) * 0x9e3779b185ebca87ULL ^
                                  uint64_t(y) * 0xc2b2ae3d27d4eb4fULL ^
                                  uint64_t(z) * 0x165667b19e3779f9ULL;
            return (hash ^ (hash >> 32)) & (heads_.size() - 1);
        };
        /*
         * Hash collisions only add distance tests. The original coordinates
         * and the squared tolerance still decide every weld.
         */
        const auto low  = glm::floor(p - 0.125);
        const auto high = glm::floor(p + 0.125);
        for (auto x = int64_t(low.x); x <= int64_t(high.x); ++x) {
            for (auto y = int64_t(low.y); y <= int64_t(high.y); ++y) {
                for (auto z = int64_t(low.z); z <= int64_t(high.z); ++z) {
                    for (int id = heads_[bucket(x, y, z)]; id >= 0; id = next_[id]) {
                        const Vec delta = point - result_.points_[id];
                        if (glm::dot(delta, delta) <= eps_ * eps_) {
                            return id;
                        }
                    }
                }
            }
        }
        if (result_.points_.size() >= std::numeric_limits<int>::max()) {
            throw std::length_error("CSG index overflow");
        }
        int id = static_cast<int>(result_.points_.size());
        result_.points_.push_back(point);
        const auto cell = glm::floor(p);
        auto&      head = heads_[bucket(int64_t(cell.x), int64_t(cell.y), int64_t(cell.z))];
        next_.push_back(head);
        head = id;
        return id;
    }

    /**
     * @brief Pair opposite sides at emission time, before making the loop visible.
     */
    ContourAssembler& topology_;

    /**
     * @brief Output boundary under construction.
     */
    Boundary& result_;

    /**
     * @brief Origin in model coordinates.
     */
    Vec origin_;

    /**
     * @brief Welding distance in model units.
     */
    double eps_;

    /**
     * @brief First welded point in each grid bucket.
     */
    std::vector<int> heads_;

    /**
     * @brief Previous point in the same bucket, indexed by output vertex.
     */
    std::vector<int> next_;
};

/**
 * @brief Retains exactly the fragments separating material and exterior.
 * @param source Source geometry or buffer.
 * @param other Target of the occupancy query.
 * @param bounds Bounds of the complete target.
 * @param cuts Segments per contacted source polygon.
 * @param right True when emitting the second operand.
 * @param op Operation to perform.
 * @param output Destination for computed values.
 * @param origins Optional output face lineage.
 */
void Collect(
    const FaceIndex&            source,
    const FaceIndex&            other,
    const Bounds&               bounds,
    const Cuts&                 cuts,
    bool                        right,
    Boolean                     op,
    Collector&                  output,
    std::vector<BooleanOrigin>* origins) {
    /*
     * Keep a face exactly when crossing it changes material membership. Coincident
     * sheets have one owner, which eliminates internal walls for touching inputs.
     */
    unsigned f    = 0;
    auto     emit = [&](int side, const auto& append) {
        if (right && std::abs(side) == 2) {
            return;
        }
        const bool near    = side == 1 || side == 2;
        const bool far     = side == 1 || side == -2;
        const bool inside  = right ? Evaluate(op, near, true) : Evaluate(op, true, near);
        const bool outside = right ? Evaluate(op, far, false) : Evaluate(op, false, far);
        if (inside == outside) {
            return;
        }
        if (append(outside) && origins) {
            origins->resize(output.Count(), {size_t(right), source.Source(f), outside});
        }
    };
    const auto clipped = [&](std::span<const Vec> loop, int side, std::span<const Vec> contacts) {
        emit(side, [&](bool reverse) { return output.Add(loop, reverse, contacts); });
    };
    UncutRegions     regions(source, other, bounds, cuts);
    std::vector<int> slots;

    for (; f < source.Count(); ++f) {
        if (source.Parent(f) != f) {
            continue;
        }
        if (auto cut = cuts.find(f); cut != cuts.end()) {
            DivideFace(source, f, other, cut->second, clipped);
            continue;
        }
        emit(regions.Classify(f), [&](bool reverse) {
            if (slots.empty()) {
                slots.assign(source.PointCount(), -1);
            }
            return output.Retain(source, source.Outline(f), reverse, slots);
        });
    }
}

/**
 * @brief Clips once, optionally separating material sectors at singular contacts.
 * @param a First operand.
 * @param b Second operand.
 * @param op Operation to perform.
 * @param extra Optional second solid when contact would otherwise pinch a vertex or an edge.
 * @param origins Optional output face lineage, rebuilt from the emitted loops.
 * @return Shared ownership of the resulting const boundary.
 * @throws std::domain_error Invalid solid extent.
 */
std::shared_ptr<const Boundary> ClipBoundaries(
    const Boundary&                  a,
    const Boundary&                  b,
    Boolean                          op,
    std::vector<BooleanOrigin>*      origins,
    std::shared_ptr<const Boundary>* extra) {
    if (op < Boolean::UNION || op > Boolean::XOR) {
        throw std::invalid_argument("Unknown solid operation");
    }
    if (origins) {
        origins->clear();
    }
    const auto first = Measure(a), second = Measure(b);
    if (!first.Overlaps(second)) {
        ContourAssembler topology;
        auto             result = std::make_shared<Boundary>();
        const bool       left = Evaluate(op, true, false), right = Evaluate(op, false, true);
        const auto       points  = (left ? a.points_.size() : 0) + (right ? b.points_.size() : 0);
        const auto       corners = (left ? a.corners_.size() : 0) + (right ? b.corners_.size() : 0);
        topology.Reserve(points, corners);
        result->points_.reserve(points);
        result->corners_.reserve(corners);
        result->offsets_.reserve(1 + (left ? a.Count() : 0) + (right ? b.Count() : 0));
        if (left) {
            Append(topology, *result, a, 0, origins);
        }
        if (right) {
            Append(topology, *result, b, 1, origins);
        }
        topology.Finish(*result);
        return result;
    }
    Bounds world = first;
    world.Extend(second);
    const double eps = std::max(
        glm::length(world.high_ - world.low_) * 1e-10,
        std::max(glm::length(world.high_), glm::length(world.low_)) * 1e-14);
    if (!(eps > 0 && std::isfinite(eps))) {
        throw std::domain_error("Invalid solid extent");
    }
    /*
     * Intersection segments, bounds and face indices depend only on the
     * operands. Reuse them for both directed differences at a contact.
     */
    FaceIndex left(a, eps), right(b, eps);
    Cuts      leftCuts, rightCuts;
    Intersections(left, right, leftCuts, rightCuts);
    const auto assemble = [&](Boolean operation) {
        auto             result = std::make_shared<Boundary>();
        ContourAssembler topology;
        const bool       both     = operation == Boolean::UNION || operation == Boolean::XOR;
        const auto       estimate = both ? a.points_.size() + b.points_.size()
                                         : std::max(a.points_.size(), b.points_.size());
        const auto       corners  = both ? a.corners_.size() + b.corners_.size()
                                         : std::max(a.corners_.size(), b.corners_.size());
        const auto       faces    = both ? a.Count() + b.Count() : std::max(a.Count(), b.Count());
        topology.Reserve(estimate, corners);
        result->corners_.reserve(corners);
        result->offsets_.reserve(1 + faces);
        if (origins) {
            origins->reserve(faces);
        }
        Collector output(topology, *result, world.low_, eps, estimate);
        Collect(left, right, second, leftCuts, false, operation, output, origins);
        Collect(right, left, first, rightCuts, true, operation, output, origins);
        topology.Finish(*result);
        return result;
    };
    try {
        return assemble(op);
    } catch (const SingularWeld&) {
        /*
         * A tangent union can be separated only if there is no common
         * volume. Keep the explicit contact endpoints in both contours.
         */
        if (!extra || (op != Boolean::XOR &&
                       (op != Boolean::UNION || assemble(Boolean::INTERSECTION)->Count()))) {
            throw;
        }
        auto firstPart = assemble(Boolean::A_NOT_B);
        *extra         = assemble(Boolean::B_NOT_A);
        return firstPart;
    }
}

}

/**
 * @brief Emits a single closed boundary for solid and editable mesh callers.
 * @param a First immutable operand.
 * @param b Second immutable operand.
 * @param op Requested set operation.
 * @param origins Optional original face and operand per emitted fragment.
 * @return A single boundary with all sides paired, including an empty result.
 * @throws std::domain_error If no embedded single boundary can be assembled.
 */
std::shared_ptr<const Detail::Boundary> Detail::CombineBoundaries(
    const Boundary&             a,
    const Boundary&             b,
    Boolean                     op,
    std::vector<BooleanOrigin>* origins) {
    return ClipBoundaries(a, b, op, origins, nullptr);
}

/**
 * @brief Evaluates the requested operation using the current inputs.
 * @param a First operand.
 * @param b Second operand.
 * @param result Destination for the result.
 * @param op Operation to perform.
 * @return True on success, false if the input or operation is invalid.
 */
bool Compute(CsgPolygon* a, CsgPolygon* b, CsgPolygon* result, Boolean op) {
    if (!a || !b || !result || a->Empty() || b->Empty()) {
        return false;
    }
    try {
        auto first = a->Materialize(), second = b->Materialize();
        auto output       = Detail::CombineBoundaries(*first, *second, op, nullptr);
        result->boundary_ = std::move(output);
        result->ResetTransform();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

/**
 * @brief Keeps material sectors separate when their union would pinch a vertex link.
 * @param a First input shell.
 * @param b Second input shell.
 * @param parts Independent solids in input order. Preserved on failure.
 * @param op Ordered Boolean operation.
 * @return True for an exact partition, including the empty set.
 */
bool ComputeParts(
    const CsgPolygon&        a,
    const CsgPolygon&        b,
    std::vector<CsgPolygon>& parts,
    Boolean                  op) {
    if (a.Empty() || b.Empty()) {
        return false;
    }
    try {
        const auto              first = a.Materialize(), second = b.Materialize();
        std::vector<CsgPolygon> pending;
        const auto              append = [&](const std::shared_ptr<const Detail::Boundary>& shell) {
            if (shell->Count()) {
                pending.emplace_back().boundary_ = shell;
            }
        };
        std::shared_ptr<const Detail::Boundary> extra;
        append(ClipBoundaries(*first, *second, op, nullptr, &extra));
        if (extra) {
            append(extra);
        }
        parts.swap(pending);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
}

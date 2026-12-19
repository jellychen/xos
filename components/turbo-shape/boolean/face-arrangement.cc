/**
 * @file face-arrangement.cc
 * @brief Builds local halfedge rings, classifies divided regions and bridges interior holes.
 */

#include "face-arrangement.h"

#include "tessellation/face-bridges.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::TS::Detail {
namespace {
using Vec  = glm::dvec3;
using Ring = std::vector<unsigned>;

/**
 * @brief End of an angular fan in the contiguous arc array.
 */
constexpr auto kEnd = std::numeric_limits<unsigned>::max();

/**
 * @brief A directed segment and its clockwise successor at the destination.
 */
struct Arc {
    /**
     * @brief Starting vertex in the arrangement.
     */
    unsigned from_;

    /**
     * @brief Ending vertex in the arrangement.
     */
    unsigned to_;

    /**
     * @brief Next directed side on the same face cycle.
     */
    unsigned next_ = 0;

    /**
     * @brief Next outgoing arc in increasing angle at the same point.
     */
    unsigned sibling_ = kEnd;

    /**
     * @brief Projected direction in radians.
     */
    double angle_ = 0;

    /**
     * @brief Material on the left, or -1 when classification is pending.
     */
    int side_ = -1;

    /**
     * @brief Marks sides already assigned to a cycle.
     */
    bool visited_ = false;
};

/**
 * @brief Computes the squared Euclidean length of a vector.
 * @param value Value to store or compare.
 * @return Squared.
 */
double Squared(const Vec& value) {
    return glm::dot(value, value);
}

/**
 * @brief Directed segments and local faces of one input polygon.
 */
class Arrangement {
public:

    /**
     * @brief Reserves the common small case without assuming every cut adds distinct vertices.
     * @param normal Normal direction in model space.
     * @param tolerance Maximum accepted geometric error.
     * @param corners Number of input polygon corners.
     * @param cuts Number of candidate cut segments before merging.
     */
    Arrangement(const Vec& normal, double tolerance, size_t corners, size_t cuts)
        : normal_(normal), axis_(ProjectionAxis(normal)), eps_(tolerance) {
        const auto expected = corners + std::min<size_t>(cuts, 32);
        points_.reserve(expected);
        heads_.reserve(expected);
        arcs_.reserve(2 * (expected + std::min<size_t>(cuts, 32)));
    }

    /**
     * @brief Welds a candidate against existing endpoints in world units.
     * @param p Sample or position in model space.
     * @return Existing or newly allocated vertex slot.
     */
    unsigned Insert(const Vec& p) {
        for (unsigned i = 0; i < points_.size(); ++i) {
            if (Squared(points_[i] - p) <= eps_ * eps_) {
                return i;
            }
        }
        points_.push_back(p);
        heads_.push_back(kEnd);
        return static_cast<unsigned>(points_.size() - 1);
    }

    /**
     * @brief Inserts subedges in parameter order, including collinear T junctions.
     * @param first Start vertex in the local table.
     * @param second End vertex in the local table.
     * @param cutter Other surface normal, zero on shared and coplanar edges.
     */
    void Connect(unsigned first, unsigned second, const Vec& cutter) {
        if (first == second) {
            return;
        }
        const auto&  start     = points_[first];
        const auto   direction = points_[second] - start;
        const auto   length2   = Squared(direction);
        const double side      = glm::dot(glm::cross(normal_, direction), cutter);
        const int    classification =
            std::abs(side) < 1e-12 * std::sqrt(length2) ? -1 : (side < 0 ? 1 : 0);
        ordered_.clear();
        for (unsigned i = 0; i < points_.size(); ++i) {
            if (i == first || i == second) {
                continue;
            }
            const auto   delta = points_[i] - start;
            const double t     = glm::dot(delta, direction);
            if (t > 0 && t < length2 &&
                Squared(glm::cross(delta, direction)) <= eps_ * eps_ * length2) {
                ordered_.emplace_back(t, i);
            }
        }
        std::sort(ordered_.begin(), ordered_.end());
        for (auto [distance, id] : ordered_) {
            Link(first, id, classification);
            first = id;
        }
        Link(first, second, classification);
    }

    /**
     * @brief Measures the area of the supplied geometry.
     * @param loop Boundary indices in cyclic order.
     * @return Computed double.
     */
    double Area(const Ring& loop) const {
        const auto& p = points_[loop[0]];
        Vec         normal(0);
        for (size_t i = 2; i < loop.size(); ++i) {
            normal += glm::cross(points_[loop[i - 1]] - p, points_[loop[i]] - p);
        }

        return glm::dot(normal, normal_) * 0.5;
    }

    /**
     * @brief Extracts cycles, assigns contained holes and emits simple polygons.
     * @param other Opposite operand for classifying ambiguous fragments.
     * @param emit Receives a polygon and its occupancy.
     */
    void Extract(const FaceIndex& other, const EmitLoop& emit) {
        /*
         * Each incoming side turns onto the previous direction in the
         * angular fan. Isolated contact points do not own an outgoing arc.
         */
        std::vector<unsigned> contacts;
        for (unsigned point = 0; point < heads_.size(); ++point) {
            const auto first = heads_[point];
            if (first == kEnd || arcs_[first].sibling_ == kEnd) {
                contacts.push_back(point);
            }
            if (first == kEnd) {
                continue;
            }
            auto previous = first;
            for (auto arc = arcs_[first].sibling_; arc != kEnd; arc = arcs_[arc].sibling_) {
                arcs_[arc ^ 1].next_ = previous;
                previous             = arc;
            }
            arcs_[first ^ 1].next_ = previous;
        }
        std::vector<Ring>   loops;
        std::vector<double> areas;
        std::vector<int>    sides;
        for (unsigned i = 0; i < arcs_.size(); ++i) {
            if (arcs_[i].visited_) {
                continue;
            }
            Ring loop;
            int  side = -1;
            for (auto j = i; !arcs_[j].visited_; j = arcs_[j].next_) {
                auto& arc    = arcs_[j];
                arc.visited_ = true;
                loop.push_back(arc.from_);
                if (arc.side_ >= 0) {
                    side = arc.side_;
                }
            }
            const double area = Area(loop);
            if (std::abs(area) <= eps_ * eps_) {
                continue;
            }
            loops.push_back(std::move(loop));
            areas.push_back(area);
            sides.push_back(side);
        }

        /*
         * A cut completely surrounded by a face creates a second boundary component.
         * Its clockwise cycle belongs to the smallest enclosing positive cycle.
         */
        std::vector<std::vector<size_t>> holes(loops.size());
        for (size_t h = 0; h < loops.size(); ++h) {
            if (areas[h] >= 0) {
                continue;
            }
            size_t parent = loops.size();
            for (size_t r = 0; r < loops.size(); ++r) {
                if (areas[r] <= -areas[h] * (1 + 1e-12) ||
                    (parent < loops.size() && areas[r] >= areas[parent])) {
                    continue;
                }
                if (Contains(loops[r], points_[loops[h][0]])) {
                    parent = r;
                }
            }
            if (parent < loops.size()) {
                holes[parent].push_back(h);
            }
        }
        /*
         * The directed cycles are complete. Reuse the fan directory to
         * detect repeated vertices without a hash allocation per fragment.
         */
        auto marks = std::move(heads_);
        std::fill(marks.begin(), marks.end(), kEnd);
        std::vector<Vec> polygon;
        std::vector<Vec> interior;
        for (size_t r = 0; r < loops.size(); ++r) {
            if (areas[r] <= 0) {
                continue;
            }
            const auto& loop = loops[r];
            const int   side = sides[r] >= 0 ? sides[r] : other.Classify(Interior(loop), normal_);
            auto        publish = [&](const Ring& contour) {
                polygon.clear();
                for (auto id : contour) {
                    polygon.push_back(points_[id]);
                }
                /*
                 * An isolated point or the tip of a dangling segment has
                 * no polygon side to weld. Reserve its location only in
                 * the retained region, excluding any cut-out holes.
                 */
                interior.clear();
                for (auto id : contacts) {
                    if (Contains(contour, points_[id]) &&
                        std::find(contour.begin(), contour.end(), id) == contour.end()) {
                        interior.push_back(points_[id]);
                    }
                }
                emit(polygon, side, interior);
            };
            const auto repeated = [&](unsigned id) {
                return std::exchange(marks[id], static_cast<unsigned>(r)) == r;
            };
            if (holes[r].empty() && std::none_of(loop.begin(), loop.end(), repeated)) {
                publish(loop);
                continue;
            }
            std::vector<Contour> interiors;
            for (auto h : holes[r]) {
                interiors.push_back(loops[h]);
            }

            for (const auto& part : SplitBridges(points_, loop, std::move(interiors), normal_)) {
                publish(part);
            }
        }
    }

private:

    /**
     * @brief Projects a model-space point onto the target geometry.
     * @param p Sample or position in model space.
     * @return Projected point in the target coordinate frame.
     */
    Projected Project(const Vec& p) const {
        auto result = Project2D(p, axis_);
        if (normal_[axis_] < 0) {
            result[1] = -result[1];
        }

        return result;
    }

    /**
     * @brief Links an undirected segment once and records occupancy on both sides.
     * @param a First operand.
     * @param b Second operand.
     * @param side Side.
     */
    void Link(unsigned a, unsigned b, int side) {
        if (a == b) {
            return;
        }

        for (auto edge = heads_[a]; edge != kEnd; edge = arcs_[edge].sibling_) {
            if (arcs_[edge].to_ == b) {
                return;
            }
        }
        const auto delta = Project(points_[b] - points_[a]);
        Attach(a, b, std::atan2(delta[1], delta[0]), side);
        Attach(b, a, std::atan2(-delta[1], -delta[0]), side < 0 ? -1 : 1 - side);
    }

    /**
     * @brief Inserts one outgoing side into the local angular ordering.
     * @param a Starting vertex.
     * @param b End vertex.
     * @param angle Direction in the face projection.
     * @param side Occupancy on the left of this directed segment, or unknown.
     */
    void Attach(unsigned a, unsigned b, double angle, int side) {
        const auto index = static_cast<unsigned>(arcs_.size());
        arcs_.push_back({a, b, 0, kEnd, angle, side});
        auto* slot = &heads_[a];
        while (*slot != kEnd && arcs_[*slot].angle_ <= angle) {
            slot = &arcs_[*slot].sibling_;
        }
        arcs_[index].sibling_ = std::exchange(*slot, index);
    }

    /**
     * @brief Tests enclosure in the projection plane by crossing parity.
     * @param loop Boundary indices in cyclic order.
     * @param point Point in model coordinates.
     * @return True if the specified element is present.
     */
    bool Contains(const Ring& loop, const Vec& point) const {
        const auto p      = Project(point);
        auto       a      = Project(points_[loop.back()]);
        bool       inside = false;
        for (unsigned id : loop) {
            auto b = Project(points_[id]);
            if ((a[1] > p[1]) != (b[1] > p[1]) &&
                p[0] < a[0] + (p[1] - a[1]) * (b[0] - a[0]) / (b[1] - a[1])) {
                inside = !inside;
            }
            a = b;
        }

        return inside;
    }

    /**
     * @brief Steps inside the longest edge while respecting the nearest cut.
     * @param loop Boundary indices in cyclic order.
     * @return Interior.
     */
    Vec Interior(const Ring& loop) const {
        auto a = loop.back(), b = loop.front();
        for (size_t i = 1; i < loop.size(); ++i) {
            auto j = loop[i - 1], k = loop[i];
            if (Squared(points_[k] - points_[j]) > Squared(points_[b] - points_[a])) {
                a = j;
                b = k;
            }
        }
        const Vec edge = points_[b] - points_[a], mid = (points_[a] + points_[b]) * 0.5;
        double    gap = Squared(edge) * 0.25;
        for (size_t i = 0; i < arcs_.size(); i += 2) {
            auto x = arcs_[i].from_, y = arcs_[i].to_;
            if ((x == a && y == b) || (x == b && y == a)) {
                continue;
            }
            const Vec    delta = points_[y] - points_[x], p = mid - points_[x];
            const double t = std::clamp(glm::dot(p, delta) / Squared(delta), 0.0, 1.0);
            gap            = std::min(gap, Squared(p - delta * t));
        }

        return mid + glm::normalize(glm::cross(normal_, edge)) * (0.5 * std::sqrt(gap));
    }

    /**
     * @brief Normal direction in model space.
     */
    Vec normal_;

    /**
     * @brief Coordinate dropped for planar angular ordering.
     */
    int axis_;

    /**
     * @brief Endpoint weld tolerance in model units.
     */
    double eps_;

    /**
     * @brief Point coordinates in model space.
     */
    std::vector<Vec> points_;

    /**
     * @brief Arcs in storage order.
     */
    std::vector<Arc> arcs_;

    /**
     * @brief First arc of each angular fan or kEnd for an isolated vertex.
     */
    Ring heads_;

    /**
     * @brief Intermediate vertices sorted by distance along the current segment.
     */
    std::vector<std::pair<double, unsigned>> ordered_;
};
}

/**
 * @brief Splits one source loop at all crossing and coplanar segments.
 * @param mesh Read-only surface mesh.
 * @param face Face to process.
 * @param other Opposite operand for classifying ambiguous fragments.
 * @param cuts Contact segments for this polygon.
 * @param emit Receives a polygon and its occupancy.
 */
void DivideFace(
    const FaceIndex&         mesh,
    unsigned                 face,
    const FaceIndex&         other,
    std::span<const FaceCut> cuts,
    const EmitLoop&          emit) {
    const auto  ring = mesh.Outline(face);
    Arrangement arrangement(mesh.Normal(face), mesh.Tolerance(), ring.size(), cuts.size());
    Ring        outline;
    outline.reserve(ring.size());
    for (auto id : ring) {
        outline.push_back(arrangement.Insert(mesh.Point(id)));
    }
    std::vector<std::pair<unsigned, unsigned>> endpoints;
    endpoints.reserve(cuts.size());
    for (const auto& cut : cuts) {
        auto start = arrangement.Insert(cut.first_);
        endpoints.emplace_back(start, arrangement.Insert(cut.second_));
    }
    auto previous = outline.back();
    for (auto id : outline) {
        arrangement.Connect(previous, id, Vec(0));
        previous = id;
    }

    for (size_t i = 0; i < cuts.size(); ++i) {
        arrangement.Connect(endpoints[i].first, endpoints[i].second, cuts[i].normal_);
    }
    arrangement.Extract(other, emit);
}
}

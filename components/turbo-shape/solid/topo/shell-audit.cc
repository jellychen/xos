/**
 * @file shell-audit.cc
 * @brief Detects unintended contact between faces with adaptive bounding-box tests.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "shell-audit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point    = glm::dvec3;
using Triangle = std::array<Point, 3>;

/**
 * @brief A triangle box or the aggregate bounds of a contiguous subtree.
 */
struct Bounds {
    /**
     * @brief Limits, triangle or child index, and the number of enclosed triangles.
     */
    Point    low_, high_;
    unsigned index_, count_ = 1;
};

/**
 * @brief Separates a segment from a triangle along a candidate axis in local coordinates.
 * @param t Triangle translated so its first vertex is zero.
 * @param p First endpoint in the same local system.
 * @param q Second endpoint.
 * @param axis Candidate separating direction, possibly zero.
 * @param tolerance Linear separation threshold.
 * @return True only when a strict gap is found.
 */
bool Apart(
    const Triangle& t,
    const Point&    p,
    const Point&    q,
    const Point&    axis,
    double          tolerance) noexcept {
    const double a = glm::dot(t[1], axis), b = glm::dot(t[2], axis);
    const double u = glm::dot(p, axis), v = glm::dot(q, axis);
    const double gap = tolerance * glm::length(axis);
    return std::min(u, v) > std::max({0., a, b}) + gap ||
           std::max(u, v) < std::min({0., a, b}) - gap;
}

/**
 * @brief Applies the separating axis test, including coplanar edge normals.
 * @param triangle Finite nondegenerate triangle.
 * @param first Segment endpoint unrelated to the triangle by index.
 * @param second Other endpoint of the segment.
 * @param tolerance Separation distance.
 * @return True for a crossing, an overlap or an unresolved near contact.
 */
bool Touches(
    const Triangle& triangle,
    const Point&    first,
    const Point&    second,
    double          tolerance) noexcept {
    const Point    p = first - triangle[0], q = second - triangle[0];
    const Triangle local{Point{}, triangle[1] - triangle[0], triangle[2] - triangle[0]};
    const auto     normal = glm::cross(local[1], local[2]);
    if (Apart(local, p, q, normal, tolerance)) {
        return false;
    }
    const Point direction = q - p;
    for (unsigned i = 0; i < 3; ++i) {
        const Point edge = local[(i + 1) % 3] - local[i];
        if (Apart(local, p, q, glm::cross(edge, direction), tolerance) ||
            Apart(local, p, q, glm::cross(normal, edge), tolerance)) {
            return false;
        }
    }
    return !Apart(local, p, q, glm::cross(normal, direction), tolerance);
}

/**
 * @brief Restricts contact between two triangles to their shared topological feature.
 * @param points Indexed spatial positions.
 * @param a First triangle.
 * @param b Second triangle on a different source face.
 * @param tolerance Geometric separation threshold.
 * @return True if there is any contact outside the permitted vertex or edge.
 */
bool Conflict(
    std::span<const Point> points,
    glm::uvec3             a,
    glm::uvec3             b,
    double                 tolerance) noexcept {
    const auto     has = [](glm::uvec3 t, unsigned v) { return t.x == v || t.y == v || t.z == v; };
    const unsigned common = unsigned(has(a, b.x)) + unsigned(has(a, b.y)) + unsigned(has(a, b.z));
    if (common == 3) {
        return true;
    }
    if (common == 2) {
        /*
         * Distinct planes through a common edge can meet only along its line.
         * Coplanar triangles on the same side of the edge fold over one another.
         */
        const int i = !has(b, a.x) ? 0 : !has(b, a.y) ? 1 : 2;
        const int j = !has(a, b.x) ? 0 : !has(a, b.y) ? 1 : 2;
        if (a[(i + 1) % 3] != b[(j + 2) % 3]) {
            return true;
        }
        const auto  base = points[a[(i + 1) % 3]];
        const auto  d    = points[a[(i + 2) % 3]] - base;
        const Point p = points[a[i]] - base, q = points[b[j]] - base;
        const Point u = glm::cross(d, p), v = glm::cross(d, q);
        return glm::dot(u, v) > 0. &&
               std::abs(glm::dot(u, q)) <= tolerance * std::max(glm::length(u), glm::length(v));
    }
    const Triangle first{points[a.x], points[a.y], points[a.z]};
    const Triangle second{points[b.x], points[b.y], points[b.z]};
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        /*
         * For a shared corner any overlapping radial interval reaches an opposite edge
         * of at least one triangle. Testing incident edges would report the corner itself.
         */
        if ((!common || (!has(b, a[i]) && !has(b, a[j]))) &&
            Touches(second, first[i], first[j], tolerance)) {
            return true;
        }
        if ((!common || (!has(a, b[i]) && !has(a, b[j]))) &&
            Touches(first, second[i], second[j], tolerance)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Checks triangle contacts by traversing overlapping pairs of bounding boxes.
 * @details Each node owns either a contiguous range of triangles or two adjacent
 * children. Diagonal node pairs visit both children and their cross product once.
 */
class ContactTree {
public:

    /**
     * @brief Borrows the mesh and its temporary triangle bounds for one audit.
     * @param points World-space positions.
     * @param triangles Validated indices.
     * @param labels Source faces exempt from internal checks, or an empty span.
     * @param tolerance Minimum permitted gap in world units.
     * @param boxes Temporary triangle boxes, reordered in place during construction.
     */
    ContactTree(
        std::span<const Point>         points,
        std::span<const glm::uvec3>    triangles,
        std::span<const std::uint32_t> labels,
        double                         tolerance,
        std::span<Bounds>              boxes)
        : points_(points),
          triangles_(triangles),
          labels_(labels),
          tolerance_(tolerance),
          boxes_(boxes) {
    }

    /**
     * @brief Builds and checks the hierarchy once, with the root paired to itself.
     * @return True when all overlapping leaves pass the triangle contact tests.
     */
    bool Check() {
        nodes_.reserve(boxes_.size() / 2 + 1);
        nodes_.resize(1);
        Build(0, 0, unsigned(boxes_.size()));
        return Visit(0, 0);
    }

private:

    /**
     * @brief Borrowed mesh, optional source labels and absolute separation tolerance.
     */
    std::span<const Point>         points_;
    std::span<const glm::uvec3>    triangles_;
    std::span<const std::uint32_t> labels_;
    double                         tolerance_;

    /**
     * @brief Triangle ranges partitioned by center and their hierarchy.
     */
    std::span<Bounds>   boxes_;
    std::vector<Bounds> nodes_;

    /**
     * @brief Largest leaf size and remaining broad-phase visits for an untrusted shell.
     */
    static constexpr unsigned capacity_ = 8;
    std::size_t               work_     = 128u << 20;

    /**
     * @brief Splits the longest axis, falling back to a median for skewed distributions.
     * @param id Node slot already reserved by the parent.
     * @param first First triangle box in the contiguous range.
     * @param count Number of boxes in the range.
     */
    void Build(unsigned id, unsigned first, unsigned count) {
        const auto range = boxes_.subspan(first, count);
        auto       lo = range.front().low_, hi = range.front().high_;
        for (const auto& b : range.subspan(1)) {
            lo = glm::min(lo, b.low_);
            hi = glm::max(hi, b.high_);
        }
        nodes_[id] = {lo, hi, first, count};
        if (count <= capacity_) {
            return;
        }

        /*
         * A spatial split keeps regular grids in compact contiguous groups. A
         * balanced fallback bounds recursion when the box centers nearly agree.
         */
        const auto width = hi - lo;
        const int  axis = width.x >= width.y && width.x >= width.z ? 0 : width.y >= width.z ? 1 : 2;
        const auto center = [axis](const Bounds& b) {
            return .5 * b.low_[axis] + .5 * b.high_[axis];
        };
        const auto pivot  = center(nodes_[id]);
        const auto middle = std::partition(
            range.begin(), range.end(), [&](const auto& b) { return center(b) < pivot; });
        auto left = unsigned(middle - range.begin());
        if (std::min(left, count - left) < count / 8) {
            left = count / 2;
            std::nth_element(
                range.begin(),
                range.begin() + left,
                range.end(),
                [&](const auto& a, const auto& b) { return center(a) < center(b); });
        }
        const auto child  = unsigned(nodes_.size());
        nodes_[id].index_ = child;
        nodes_.resize(child + 2);
        Build(child, first, left);
        Build(child + 1, first + left, count - left);
    }

    /**
     * @brief Compares all three intervals using the same tolerance as the narrow phase.
     * @param a First node or triangle box.
     * @param b Second node or triangle box.
     * @return True if a contact is possible.
     */
    bool Overlap(const Bounds& a, const Bounds& b) const noexcept {
        const auto gap = glm::max(b.low_ - a.high_, a.low_ - b.high_);
        return std::max({gap.x, gap.y, gap.z}) <= tolerance_;
    }

    /**
     * @brief Splits the larger range until both operands are leaves or disjoint.
     * @param i First node index.
     * @param j Second node index.
     * @return False for unintended contact or exhausted work.
     */
    bool Visit(unsigned i, unsigned j) noexcept {
        if (!work_--) {
            return false;
        }
        const auto& a = nodes_[i];
        const auto& b = nodes_[j];
        if (i != j && !Overlap(a, b)) {
            return true;
        }
        if (a.count_ > capacity_ && i == j) {
            const auto p = a.index_;
            return Visit(p, p) && Visit(p + 1, p + 1) && Visit(p, p + 1);
        }
        if (a.count_ >= b.count_ && a.count_ > capacity_) {
            return Visit(a.index_, j) && Visit(a.index_ + 1, j);
        }
        if (b.count_ > capacity_) {
            return Visit(i, b.index_) && Visit(i, b.index_ + 1);
        }
        for (unsigned u = 0; u < a.count_; ++u) {
            const auto& x = boxes_[a.index_ + u];
            for (unsigned v = i == j ? u + 1 : 0; v < b.count_; ++v) {
                if (!work_--) {
                    return false;
                }
                const auto& y = boxes_[b.index_ + v];
                if (Overlap(x, y) && (labels_.empty() || labels_[x.index_] != labels_[y.index_]) &&
                    Conflict(points_, triangles_[x.index_], triangles_[y.index_], tolerance_)) {
                    return false;
                }
            }
        }
        return true;
    }
};
}

/**
 * @brief Verifies that every packed vertex has one cycle of oriented incident corners.
 * @details Each triangle (a,b,c) contributes b to c in the link of a. Unique successors
 * and one closed cycle require exactly two opposite uses of every edge. The traversal
 * also discovers each neighboring position once and rejects disconnected components.
 * @param count Number of canonical positions, all of which must occur in the mesh.
 * @param triangles Dense indices after seam welding.
 * @return True for a connected closed oriented triangle manifold.
 */
bool ClosedTriangleFans(std::size_t count, std::span<const glm::uvec3> triangles) {
    if (count < 4 || count > triangles.size() || triangles.size() % 2 ||
        triangles.size() > UINT32_MAX / 3) {
        return false;
    }

    /*
     * Link the outgoing corners by vertex. Their positions encode the triangle
     * and corner indices without per-vertex containers or sorted edge records.
     */
    constexpr auto             kNone = UINT32_MAX;
    std::vector<std::uint32_t> head(count, kNone), next(3 * triangles.size());
    for (unsigned i = 0; i < triangles.size(); ++i) {
        const auto t = triangles[i];
        if (t.x == t.y || t.y == t.z || t.z == t.x || std::max({t.x, t.y, t.z}) >= count) {
            return false;
        }
        for (unsigned j = 0; j < 3; ++j) {
            next[3 * i + j] = head[t[j]];
            head[t[j]]      = 3 * i + j;
        }
    }

    /*
     * Move discovered list heads to the stack. A missing head on an unused
     * vertex is caught by the final count even when all other links close.
     */
    std::vector<std::uint32_t> successor(count, kNone), pending;
    pending.push_back(head[0]);
    head[0]             = kNone;
    std::size_t visited = 0;
    while (!pending.empty()) {
        const auto start = pending.back();
        pending.pop_back();
        ++visited;
        unsigned degree = 0;
        for (auto index = start; index != kNone; index = next[index]) {
            const auto t = triangles[index / 3];
            const auto b = t[(index % 3 + 1) % 3], c = t[(index % 3 + 2) % 3];
            if (successor[b] != kNone) {
                return false;
            }
            successor[b] = c;
            ++degree;
            if (head[b] != kNone) {
                pending.push_back(head[b]);
                head[b] = kNone;
            }
        }
        if (degree < 3) {
            return false;
        }

        /*
         * Consume the whole fan while clearing the scratch entries. An open
         * chain or a second fan at the same position cannot complete this walk.
         */
        const auto first   = triangles[start / 3][(start % 3 + 1) % 3];
        auto       current = first;
        for (unsigned i = 0; i < degree; ++i) {
            if (current == kNone || successor[current] == kNone) {
                return false;
            }
            const auto after   = successor[current];
            successor[current] = kNone;
            current            = after;
        }
        if (current != first) {
            return false;
        }
    }
    return visited == count;
}

/**
 * @brief Uses a sweep for small shells and a box hierarchy for larger triangle sets.
 * @param points Dense finite positions.
 * @param triangles Verified nondegenerate triangle indices.
 * @param labels Source faces already checked internally, empty to check all pairs.
 * @param tolerance Linear separation threshold.
 * @return True if the broad phase and all exact candidate checks finish without conflict.
 */
bool SeparatedShell(
    std::span<const Point>         points,
    std::span<const glm::uvec3>    triangles,
    std::span<const std::uint32_t> labels,
    double                         tolerance) {
    if (points.empty() || triangles.empty() || triangles.size() > UINT32_MAX / 2 ||
        !(tolerance >= 0. && std::isfinite(tolerance)) ||
        (!labels.empty() && labels.size() != triangles.size())) {
        return false;
    }
    auto                low = points.front(), high = low;
    std::vector<Bounds> boxes;
    boxes.reserve(triangles.size());
    for (unsigned i = 0; i < triangles.size(); ++i) {
        const auto  t       = triangles[i];
        const Point minimum = glm::min(points[t.x], glm::min(points[t.y], points[t.z]));
        const Point maximum = glm::max(points[t.x], glm::max(points[t.y], points[t.z]));
        boxes.push_back({minimum, maximum, i});
        low  = glm::min(low, minimum);
        high = glm::max(high, maximum);
    }
    if (triangles.size() > 512) {
        return ContactTree(points, triangles, labels, tolerance, boxes).Check();
    }
    const Point span = high - low;
    const int   axis = span.x >= span.y && span.x >= span.z ? 0 : span.y >= span.z ? 1 : 2;
    std::sort(boxes.begin(), boxes.end(), [axis](const auto& a, const auto& b) {
        return a.low_[axis] < b.low_[axis];
    });
    std::size_t work = 128u << 20;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const auto& a = boxes[i];
        for (std::size_t j = i + 1; j < boxes.size(); ++j) {
            const auto& b = boxes[j];
            if (b.low_[axis] > a.high_[axis] + tolerance) {
                break;
            }
            if (!work--) {
                return false;
            }
            if (!labels.empty() && labels[a.index_] == labels[b.index_]) {
                continue;
            }
            const auto gap = glm::max(b.low_ - a.high_, a.low_ - b.high_);
            if (std::max({gap.x, gap.y, gap.z}) <= tolerance &&
                Conflict(points, triangles[a.index_], triangles[b.index_], tolerance)) {
                return false;
            }
        }
    }
    return true;
}
}

}

/**
 * @file envelope.cc
 * @brief Uses convex triangle neighborhoods to bound whole patches instead of isolated samples.
 */

#include "envelope.h"

#include "base/math/nearest.h"
#include "base/math/spatial/aabb/box-tree.h"
#include "soup/tess/triangulator.h"

#include <array>
#include <cmath>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

using Triangle = std::array<glm::dvec3, 3>;
using Math::Nearest::Squared;
using XOS::TS::Detail::Bounds;

/**
 * @brief Read-only geometric reference with one box per checked triangle.
 */
class Envelope {
public:

    /**
     * @brief Indexes every source polygon, rejecting incomplete triangle streams.
     * @param soup Source owning positions for the lifetime of this index.
     * @return True for a complete nonempty decomposition.
     */
    bool Build(const Soup& soup) {
        if (!SoupTriangulator::PerformReadOnly(&soup, &stream_, true, TriangulationMode::CHECKED)) {
            return false;
        }
        points_ = soup.Vertices().View();
        std::vector<Bounds> boxes(stream_.FacesCount());
        for (size_t i = 0; i < boxes.size(); ++i) {
            for (const auto& p : Get(i)) {
                boxes[i].Extend(p);
            }
        }
        tree_.Build(boxes);
        return !boxes.empty();
    }

    /**
     * @brief Rejects uncertainty, including exhaustion of the per-triangle subdivision budget.
     * @param other Surface that must fit the current envelope.
     * @param squared Squared distance limit.
     * @return True only when every subtriangle has a convex witness.
     */
    bool Covers(const Envelope& other, double squared) const {
        for (size_t i = 0; i < other.stream_.FacesCount(); ++i) {
            unsigned budget = 8192;
            if (!Contains(other.Get(i), squared, 0, budget)) {
                return false;
            }
        }
        return true;
    }

private:

    /**
     * @brief Retrieves a triangle in model coordinates.
     * @param i Triangle number.
     * @return Double precision triangle.
     */
    Triangle Get(size_t i) const {
        const auto* ids = stream_.Indices().Data() + 3 * i;
        return {points_[ids[0]], points_[ids[1]], points_[ids[2]]};
    }

    /**
     * @brief Proves containment when all three corners lie in one convex offset triangle.
     * @param patch Source triangle or child.
     * @param squared Squared tolerance.
     * @param depth Current longest-edge split depth.
     * @param budget Remaining nodes for the original triangle.
     * @return False when a witness cannot be established within budget.
     */
    bool Contains(const Triangle& patch, double squared, unsigned depth, unsigned& budget) const {
        if (!budget || depth > 32) {
            return false;
        }
        --budget;
        const auto center = (patch[0] + patch[1] + patch[2]) / 3.;
        double     limit  = squared;
        bool       inside = false, covered = false;
        tree_.Search(
            limit,
            [&](const Bounds& box) { return box.DistanceSquared(center); },
            [&](uint32_t id) {
                if (covered) {
                    return;
                }
                const auto t    = Get(id);
                const auto near = [&](const glm::dvec3& p) {
                    return Squared(p - Math::Nearest::OnTriangle(p, t[0], t[1], t[2])) <= squared;
                };
                if (near(patch[0]) && near(patch[1]) && near(patch[2])) {
                    covered = true;
                    limit   = -1.;
                } else {
                    inside |= near(center);
                }
            });
        if (covered || !inside) {
            return covered;
        }

        /*
         * A patch spanning several target triangles may be valid. Split only that patch.
         */
        size_t edge = 0;
        for (size_t i = 1; i < 3; ++i) {
            if (Squared(patch[i] - patch[(i + 1) % 3]) >
                Squared(patch[edge] - patch[(edge + 1) % 3])) {
                edge = i;
            }
        }
        const auto a = patch[edge], b = patch[(edge + 1) % 3], c = patch[(edge + 2) % 3];
        const auto mid = (a + b) * .5;
        return Contains({a, mid, c}, squared, depth + 1, budget) &&
               Contains({mid, b, c}, squared, depth + 1, budget);
    }

    /**
     * @brief Source positions borrowed until the containment check finishes.
     */
    std::span<const glm::vec3> points_;

    /**
     * @brief Complete checked indices, owned only by this distance query.
     */
    SoupTrianglesIndicesContainer stream_;

    /**
     * @brief Nearest-triangle search index for this direction of the check.
     */
    XOS::TS::Detail::BoxTree tree_;
};

}

/**
 * @brief Bounds the deviation of both removed and newly exposed surfaces.
 * @param source Original polygons.
 * @param target Candidate at publication precision.
 * @param limit Model-space distance budget.
 * @return True if both directions pass the convex containment test.
 */
bool WithinEnvelope(const Soup& source, const Soup& target, double limit) {
    Envelope     a, b;
    const double squared = limit * limit;
    return std::isfinite(squared) && a.Build(source) && b.Build(target) && a.Covers(b, squared) &&
           b.Covers(a, squared);
}

}

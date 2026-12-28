/**
 * @file vertex-chamfer.cc
 * @brief Imprints the common edges of trihedral corner tools and removes the selected tips.
 * @details Adapted from SolidCraft vertex_chamfer and SMLib SmMerge. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "vertex-chamfer.h"
#include "corner-tools.h"
#include "solid/boolean/boolean.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point         = glm::dvec3;
using Index         = std::uint32_t;
using Ring          = std::vector<Index>;
constexpr auto kNew = VertexChamferHistory::kGenerated;

/**
 * @brief Excludes any boundary whose original trims or supports would be lost.
 * @param shell Source boundary.
 * @return True for a straight planar shell with exact shared endpoints.
 */
[[nodiscard]] bool Supported(const Boundary& shell) {
    const auto& g = shell.geometry_;
    if (shell.seams_ && !shell.seams_->Corners().empty()) {
        return false;
    }
    return !g ||
           (std::ranges::all_of(
                g->surfaces_,
                [](const Surface& s) { return std::get_if<PlaneForm>(s.Form()) != nullptr; }) &&
            std::ranges::none_of(g->curves_, [](const auto& curve) { return bool(curve); }));
}

/**
 * @brief Checks the original bounded intersection when the support plane also crosses remote faces.
 * @param body Immutable source.
 * @param cut Corner plane and three contact points.
 * @return True if the tool removes the planned tetrahedron alone.
 */
[[nodiscard]] bool LocalMaterial(const Body& body, const CornerCut& cut) {
    const auto& shell = body.Shell();
    const auto  at    = shell.vertices_[cut.vertex_];
    const auto& p     = cut.points_;
    const Point normal(cut.plane_);
    /*
     * When only the selected vertex lies on the positive side, the three
     * incident edges delimit the entire intersection. A remote positive
     * vertex instead requires the finite, grown Boolean tool.
     */
    const bool local = std::ranges::all_of(shell.vertices_, [&](const Point& v) {
        return v == at || v == p[0] || v == p[1] || v == p[2] || glm::dot(normal, v - p[0]) < 0.;
    });
    if (local) {
        return true;
    }
    const auto           mid = (p[0] + p[1] + p[2]) * (1. / 3.);
    std::array<Point, 4> q;
    for (unsigned i = 0; i < 3; ++i) {
        q[i] = mid + (p[i] - mid) * 2.;
    }
    q[3] = at + (at - mid) * .5;
    if (glm::dot(glm::cross(q[1] - q[0], q[2] - q[0]), normal) > 0.) {
        std::swap(q[1], q[2]);
    }
    std::array<PlanarFace, 4> faces;
    faces[0].outer_ = {0, 1, 2};
    faces[1].outer_ = {0, 3, 1};
    faces[2].outer_ = {1, 3, 2};
    faces[3].outer_ = {2, 3, 0};
    const auto tool = Body::FromFaces(q, faces);
    if (!tool) {
        return false;
    }
    const auto taken = Boolean(body, tool, BoolOp::INTERSECT);
    if (!taken || taken->size() != 1) {
        return false;
    }
    const auto& part = taken->front();
    return part.Shell().vertices_.size() == 4 && part.Shell().faces_.size() == 4 &&
           std::abs(part.Volume() - cut.volume_) <= 1.e-6 * cut.volume_ + 1.e-12;
}

/**
 * @brief Shared endpoint assignments for the original edge uses and the new chamfer faces.
 */
struct Imprint {
    /**
     * @brief One new starting vertex per old directed use, indexed by its position in the shell.
     */
    Ring starts_;
    /**
     * @brief Compact vertices and faces ready for independent shell inspection.
     */
    std::vector<Point>      points_;
    std::vector<PlanarFace> faces_;
    /**
     * @brief Source face numbers and the three generating edges of each new face.
     */
    VertexChamferHistory history_;
};

/**
 * @brief Assigns the two ends of every retained edge exactly once across adjacent tips.
 * @param body Original solid.
 * @param cuts Checked plans, with contacts in world-axis order.
 * @param shape Empty edit workspace.
 * @return False for nonconvex input, interfering tools, inconsistent picks or cancellation.
 */
[[nodiscard]] bool Contacts(const Body& body, std::span<const CornerCut> cuts, Imprint& shape) {
    const auto& shell    = body.Shell();
    const auto& original = shell.vertices_;
    Ring        retained(original.size(), kNew);
    for (const auto& cut : cuts) {
        retained[cut.vertex_] = 0;
    }
    shape.points_.reserve(original.size() + 2 * cuts.size());
    for (Index i = 0; i < original.size(); ++i) {
        if (retained[i] == kNew) {
            retained[i] = Index(shape.points_.size());
            shape.points_.push_back(original[i]);
        } else {
            retained[i] = kNew;
        }
    }
    shape.starts_.reserve(shell.uses_.size());
    for (const auto& use : shell.uses_) {
        shape.starts_.push_back(retained[use.vertex_]);
    }
    shape.faces_.reserve(shell.faces_.size() + cuts.size());
    shape.history_.faces_.reserve(shell.faces_.size() + cuts.size());
    shape.history_.corners_.reserve(cuts.size());
    for (const auto& cut : cuts) {
        if (WorkScope::Cancelled() || !LocalMaterial(body, cut)) {
            return false;
        }
        const auto at = original[cut.vertex_];
        Ring       triangle;
        triangle.reserve(3);
        for (int i = 0; i < 3; ++i) {
            auto pair = shell.edges_[cut.edges_[i]];
            if (shell.uses_[pair.x].vertex_ != cut.vertex_) {
                std::swap(pair.x, pair.y);
            }
            const auto& use    = shell.uses_[pair.y];
            const auto& face   = shell.faces_[shell.loops_[use.loop_].face_];
            const auto  normal = glm::cross(face.plane_.du_, face.plane_.dv_);
            /*
             * The third incident edge must enter the interior half-space
             * of this support. A reentrant corner is not a removable tip.
             */
            const auto far   = original[shell.uses_[pair.y].vertex_];
            const auto next  = shell.uses_[use.next_].edge_;
            const auto third = next == cut.edges_[(i + 1) % 3] ? (i + 2) % 3 : (i + 1) % 3;
            if (!(glm::dot(normal, cut.points_[third] - at) < 0.)) {
                return false;
            }
            const auto p     = cut.points_[i];
            auto&      id    = shape.starts_[pair.x];
            const auto other = shape.starts_[pair.y];
            if (other != kNew) {
                const auto& end    = shape.points_[other];
                const auto  length = glm::length(far - at);
                if (glm::length(p - end) <= Detail::CornerLengthSlack(at, far, length)) {
                    id = other;
                }
            }
            if (id == kNew) {
                id = Index(shape.points_.size());
                shape.points_.push_back(p);
            }
            triangle.push_back(id);
        }
        const auto a = shape.points_[triangle[0]];
        const auto span =
            glm::cross(shape.points_[triangle[1]] - a, shape.points_[triangle[2]] - a);
        if (glm::dot(span, Point(cut.plane_)) < 0.) {
            std::swap(triangle[1], triangle[2]);
        }
        if (std::abs(glm::length(span) * .5 - cut.area_) > 1.e-6 * cut.area_ + 1.e-12) {
            return false;
        }
        shape.history_.corners_.emplace_back(Index(shape.faces_.size()), cut.edges_);
        shape.history_.faces_.push_back(kNew);
        shape.faces_.emplace_back().outer_ = std::move(triangle);
    }
    return true;
}

/**
 * @brief Clips all outer and hole loops at their original directed edge uses.
 * @param body Immutable source.
 * @param shape New endpoints and cap faces. Receives the surviving source faces.
 * @return False if clipping would leave an orphan hole or unresolved boundary.
 */
[[nodiscard]] bool ClipFaces(const Body& body, Imprint& shape) {
    const auto& shell = body.Shell();
    for (Index i = 0; i < shell.faces_.size(); ++i) {
        if (i % 64 == 0 && WorkScope::Cancelled()) {
            return false;
        }
        PlanarFace face;
        face.plane_      = shell.faces_[i].plane_;
        const auto loops = body.FaceLoops(i);
        for (std::size_t j = 0; j < loops.size(); ++j) {
            const auto& loop = loops[j];
            auto&       ring = j ? face.holes_.emplace_back() : face.outer_;
            ring.reserve(loop.size_ + 2);
            for (Index k = loop.first_; k < loop.first_ + loop.size_; ++k) {
                const auto a = shape.starts_[k], b = shape.starts_[shell.uses_[k].twin_];
                if (ring.empty() || ring.back() != a) {
                    ring.push_back(a);
                }
                if (a != b) {
                    ring.push_back(b);
                }
            }
            if (ring.size() > 1 && ring.front() == ring.back()) {
                ring.pop_back();
            }
            if (ring.size() < 3 && loops.size() != 1) {
                return false;
            }
        }
        if (face.outer_.size() >= 3) {
            shape.faces_.push_back(std::move(face));
            shape.history_.faces_.push_back(i);
        }
    }
    return true;
}

/**
 * @brief Encodes an unordered pair of dense corner ids.
 * @param a Start vertex.
 * @param b End vertex.
 * @return Unique undirected edge key.
 */
[[nodiscard]] std::uint64_t Key(Index a, Index b) noexcept {
    return (std::uint64_t(std::min(a, b)) << 32) | std::max(a, b);
}

/**
 * @brief Pairs each surviving edge with its original source, including doubly trimmed edges.
 * @param source Immutable boundary.
 * @param result Validated output shell.
 * @param shape Endpoint map and provisional history.
 * @return False if two source edges claim the same interval.
 */
[[nodiscard]] bool Record(const Boundary& source, const Body& result, Imprint& shape) {
    std::vector<std::pair<std::uint64_t, Index>> edges;
    edges.reserve(source.edges_.size());
    for (Index e = 0; e < source.edges_.size(); ++e) {
        const auto pair = source.edges_[e];
        const auto a = shape.starts_[pair.x], b = shape.starts_[pair.y];
        if (a != b) {
            edges.emplace_back(Key(a, b), e);
        }
    }
    std::sort(edges.begin(), edges.end());
    for (std::size_t i = 1; i < edges.size(); ++i) {
        if (edges[i - 1].first == edges[i].first) {
            return false;
        }
    }
    const auto count   = result.Shell().edges_.size();
    auto&      origins = shape.history_.edges_;
    origins.reserve(count);
    std::size_t mapped = 0;
    for (Index e = 0; e < count; ++e) {
        const auto pair = result.EdgeVertices(e).value();
        const auto key  = Key(pair.x, pair.y);
        const auto it   = std::lower_bound(
            edges.begin(), edges.end(), key, [](const auto& item, std::uint64_t value) {
                return item.first < value;
            });
        if (it != edges.end() && it->first == key) {
            origins.push_back(it->second);
            ++mapped;
        } else {
            origins.push_back(kNew);
        }
    }
    return mapped == edges.size();
}
}

/**
 * @brief Removes tetrahedral corners, checking the material lost and final manifold.
 * @param body Immutable input solid.
 * @param vertices Model points selecting distinct three-edge corners.
 * @param distances Three positive setbacks in world-axis order.
 * @param history Optional source maps, updated only if every corner succeeds.
 * @return Closed edited body or an invalid handle if the operation cannot be verified.
 */
Body ChamferVertices(
    const Body&            body,
    std::span<const Point> vertices,
    Point                  distances,
    VertexChamferHistory*  history) {
    if (!body || !Supported(body.Shell())) {
        return {};
    }
    const auto cuts = PlanVertexChamfers(body, vertices, distances);
    Imprint    shape;
    if (!cuts || !Contacts(body, *cuts, shape) || !ClipFaces(body, shape)) {
        return {};
    }
    const auto result = Body::FromFaces(shape.points_, shape.faces_);
    if (!result || WorkScope::Cancelled() || !result.Check()) {
        return {};
    }
    double removed = 0.;
    for (const auto& cut : *cuts) {
        removed += cut.volume_;
    }
    const double loss     = body.Volume() - result.Volume();
    const auto   rounding = 64. * std::numeric_limits<double>::epsilon() * body.Volume();
    if (!(std::abs(loss - removed) <= 1.e-6 * removed + 1.e-12 + rounding) ||
        (history && !Record(body.Shell(), result, shape)) || WorkScope::Cancelled()) {
        return {};
    }
    if (history) {
        *history = std::move(shape.history_);
    }
    return result;
}

}

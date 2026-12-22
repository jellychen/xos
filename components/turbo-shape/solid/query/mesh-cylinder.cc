/**
 * @file mesh-cylinder.cc
 * @brief Selects cylindrical faces from labeled tessellations in world space.
 * @details Adapted from SolidCraft kernel-solidcore topo and geom compare. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "body-query.h"
#include "face-index.h"
#include "round-wall.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Point         = glm::dvec3;
constexpr auto kFar = std::numeric_limits<double>::infinity();

/**
 * @brief Projects a point into the seven closest regions of a display triangle.
 * @param p World pick.
 * @param a First corner.
 * @param b Second corner.
 * @param c Third corner.
 * @return Nearest point with the reference fallback for collapsed regions.
 */
Point TriangleFoot(Point p, Point a, Point b, Point c) noexcept {
    const auto ab = b - a, ac = c - a;
    const auto u = glm::dot(ab, p - a), v = glm::dot(ac, p - a);
    if (u <= 0. && v <= 0.) {
        return a;
    }
    const auto s = glm::dot(ab, p - b), t = glm::dot(ac, p - b);
    if (s >= 0. && t <= s) {
        return b;
    }
    const auto wc = u * t - s * v;
    if (wc <= 0. && u >= 0. && s <= 0.) {
        return u > s ? a + ab * (u / (u - s)) : a;
    }
    const auto m = glm::dot(ab, p - c), n = glm::dot(ac, p - c);
    if (n >= 0. && m <= n) {
        return c;
    }
    const auto wb = m * v - u * n;
    if (wb <= 0. && v >= 0. && n <= 0.) {
        return v > n ? a + ac * (v / (v - n)) : a;
    }
    const auto wa = s * n - m * t;
    if (wa <= 0. && t >= s && m >= n) {
        const auto den = (t - s) + (m - n);
        return den > 0. ? b + (c - b) * ((t - s) / den) : b;
    }
    const auto sum = wa + wb + wc;
    return std::abs(sum) < 1.e-300 ? a : a + ab * (wb / sum) + ac * (wc / sum);
}

/**
 * @brief Validates parallel buffers before indexed access.
 * @param mesh Caller-provided chart tessellation.
 * @return True for a successful mesh with matching buffer sizes.
 */
bool Labeled(const RenderMesh& mesh) noexcept {
    return mesh && Detail::Finite(mesh.origin_) &&
           mesh.triangle_faces_.size() == mesh.triangles_.size() &&
           mesh.positions_.size() == mesh.normals_.size();
}

/**
 * @brief Accumulates a cylinder's axial range and optional signed radial normal sum.
 * @param mesh Labeled display triangles.
 * @param face Native face tag.
 * @param wall Selected support, updated on success.
 * @param readSide Use mesh normals for the material side.
 * @return False for absent triangles or invalid buffers.
 */
bool Measure(const RenderMesh& mesh, std::size_t face, CylinderFace& wall, bool readSide) noexcept {
    double low = kFar, high = -kFar, sum = 0.;
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        if (mesh.triangle_faces_[i] != face) {
            continue;
        }
        const auto tri = mesh.triangles_[i];
        for (auto k : {tri.x, tri.y, tri.z}) {
            if (k >= mesh.positions_.size()) {
                return false;
            }
            const auto p = mesh.origin_ + Point(mesh.positions_[k]) - wall.axis_point_;
            const auto h = glm::dot(p, wall.axis_);
            if (!std::isfinite(h)) {
                return false;
            }
            low  = std::min(low, h);
            high = std::max(high, h);
            if (readSide) {
                sum += glm::dot(Point(mesh.normals_[k]), p - wall.axis_ * h);
            }
        }
    }
    if (low > high || !std::isfinite(sum)) {
        return false;
    }
    wall.range_ = {low, high};
    if (readSide) {
        wall.internal_ = sum < 0.;
    }
    return true;
}
}

/**
 * @brief Reads the axial extent and material side from a labeled display mesh.
 * @param mesh Tessellation of this snapshot with world offset and normals.
 * @param face Native wall number.
 * @return Cylinder in its native frame or no value without matching facets.
 */
std::optional<CylinderFace> BodyQuery::MeshCylinder(const RenderMesh& mesh, std::size_t face)
    const {
    if (!index_ || !Labeled(mesh)) {
        return {};
    }
    auto wall = Detail::RoundWall(index_->body_.Shell(), face, false);
    if (!wall || !Measure(mesh, face, *wall, true)) {
        return {};
    }
    return wall;
}

/**
 * @brief Selects a cylinder near a display pick with a preference for shared rims.
 * @param point World pick position.
 * @param mesh Optional precomputed tessellation of this snapshot.
 * @return Cylinder in canonical axis direction or no value for another closest face.
 */
std::optional<CylinderFace> BodyQuery::CylinderFaceAt(Point point, const RenderMesh* mesh) const {
    if (!index_ || !Detail::Finite(point) || !index_->body_.Shell().geometry_) {
        return {};
    }
    const auto& shell     = index_->body_.Shell();
    const auto  size      = index_->PickSize();
    const auto  tolerance = std::max(size * 1.e-3, 1.e-3);
    if (shell.vertices_.empty()) {
        return {};
    }
    RenderMesh generated;
    if (!mesh) {
        generated = index_->body_.Triangulate(tolerance, shell.vertices_.front());
        mesh      = &generated;
    }
    if (!Labeled(*mesh)) {
        return {};
    }

    // The dense face order supplies the reference tie break without a hash table or sort.
    std::vector<double> distances(shell.faces_.size(), kFar);
    double              nearest = kFar;
    for (std::size_t i = 0; i < mesh->triangles_.size(); ++i) {
        const auto face = mesh->triangle_faces_[i];
        const auto tri  = mesh->triangles_[i];
        if (face >= distances.size() ||
            std::max({tri.x, tri.y, tri.z}) >= mesh->positions_.size()) {
            return {};
        }
        const auto position = [&](unsigned k) {
            return mesh->origin_ + Point(mesh->positions_[k]);
        };
        const auto foot = TriangleFoot(point, position(tri.x), position(tri.y), position(tri.z));
        const auto d    = glm::distance(foot, point);
        if (!std::isfinite(d)) {
            return {};
        }
        distances[face] = std::min(distances[face], d);
        nearest         = std::min(nearest, d);
    }
    if (nearest > size * .05) {
        return {};
    }

    const auto                  epsilon = std::max(size * 1.e-12, 1.e-12);
    std::optional<CylinderFace> result;
    double                      best = kFar;
    for (std::size_t face = 0; face < distances.size(); ++face) {
        auto score = distances[face];
        if (score > nearest + tolerance) {
            continue;
        }
        auto candidate = Detail::RoundWall(shell, face, true);
        if (candidate) {
            if (!Measure(*mesh, face, *candidate, false)) {
                return {};
            }
            score = std::min(score, candidate->Off(point));
        }
        if (score < best - epsilon || (std::abs(score - best) <= epsilon && !result && candidate)) {
            best   = score;
            result = candidate;
        }
    }
    return result;
}

}

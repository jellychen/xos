/**
 * @file op-cut-context.cc
 * @brief Intersects a polygon with a plane, retaining disjoint intervals of concave faces.
 */

#include "op-cut-context.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Surface::EdgeOps::Detail {

/**
 * @brief Sorts crossings along the intersection line and rejects exterior intervals by parity.
 * @param mesh Read-only source with oriented face loops.
 * @param face Original face to inspect.
 * @param plane Section plane in the model frame.
 * @param sections Receives the interior chords of this face.
 * @return True when at least one new chord is required.
 */
bool SliceFace(
    const Mesh&           mesh,
    Face                  face,
    const Math3D::Plane&  plane,
    std::vector<Section>& sections) {
    sections.clear();
    if (!mesh.Available(face)) {
        return false;
    }

    const glm::dvec3 normal(plane.GetNormal());
    const double     offset   = plane.GetDistance();
    const auto       position = [&](Vertex vertex) {
        const auto& p = mesh.GetPosition(vertex);
        return glm::dvec3(p[0], p[1], p[2]);
    };
    const auto distance = [&](const glm::dvec3& p) {
        const double projection = glm::dot(normal, p);
        const double error      = std::numeric_limits<Scalar>::epsilon() *
                             (glm::dot(glm::abs(normal), glm::abs(p)) + std::abs(offset));
        return std::abs(projection - offset) <= error ? 0. : projection - offset;
    };

    /*
     * Reject untouched faces without allocating any crossing storage. Neighbors
     * classify shared corners using the same coordinate-dependent tolerance.
     */
    bool positive = false, negative = false;
    for (const auto vertex : mesh.Vertices(face)) {
        const double side = distance(position(vertex));
        positive |= side > 0;
        negative |= side < 0;
    }
    if (!positive || !negative) {
        return false;
    }

    std::vector<CutPoint> points;
    points.reserve(2);
    for (const auto side : mesh.Halfedges(face)) {
        const auto from = mesh.FromVertex(side);
        const auto a    = position(from);
        const auto b    = position(mesh.ToVertex(side));
        const auto da = distance(a), db = distance(b);
        if (da == 0) {
            points.push_back({a, from, {}});
        } else if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
            points.push_back({a + (b - a) * (da / (da - db)), {}, mesh.GetEdge(side)});
        }
    }
    if (points.size() < 2) {
        return false;
    }
    if (points.size() == 2) {
        sections.push_back({points.front(), points.back()});
        return true;
    }

    /*
     * Multiple intervals occur at reentrant corners. Cast a ray parallel to the
     * section, counting a corner only on the side with positive signed distance.
     * A coincident boundary interval is already part of the mesh.
     */
    const auto origin  = points.front().position_;
    const auto axis    = points[1].position_ - origin;
    const auto project = [&](const glm::dvec3& p) { return glm::dot(axis, p - origin); };
    std::sort(points.begin(), points.end(), [&](const CutPoint& a, const CutPoint& b) {
        return project(a.position_) < project(b.position_);
    });
    for (size_t i = 1; i < points.size(); ++i) {
        const auto& left  = points[i - 1];
        const auto& right = points[i];
        if (left.vertex_.IsValid() && right.vertex_.IsValid() &&
            mesh.FindHalfedge(left.vertex_, right.vertex_).IsValid()) {
            continue;
        }
        const double middle = (project(left.position_) + project(right.position_)) * 0.5;
        bool         inside = false;
        for (const auto side : mesh.Halfedges(face)) {
            const auto   a = position(mesh.FromVertex(side)), b = position(mesh.ToVertex(side));
            const double da = distance(a), db = distance(b);
            if ((da > 0) != (db > 0) && project(a + (b - a) * (da / (da - db))) > middle) {
                inside = !inside;
            }
        }
        if (inside) {
            sections.push_back({left, right});
        }
    }
    return !sections.empty();
}

}

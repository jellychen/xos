/**
 * @file knife-cap.cc
 * @brief Closes plane sections using simple polygons, nested holes and the original rim charts.
 */

#include "knife-plan.h"

#include "surface/algorithms/face-partition.h"
#include "surface/scoped-recycler.h"
#include "tessellation/face-bridges.h"
#include "tessellation/planar-projection.h"

#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Surface::FaceOps::Detail {
namespace {
using XOS::TS::Detail::Contour;
using XOS::TS::Detail::Project2D;
using Vector = glm::dvec3;

/**
 * @brief Classifies a point of a disjoint hole by parity in the selected projection.
 * @param points Compact section coordinates.
 * @param loop Projected perimeter in outgoing cap order.
 * @param sample One vertex of an interior contour.
 * @param axis Dominant component of the cutting direction.
 * @return True inside the projected perimeter.
 */
bool Contains(std::span<const Vector> points, const Contour& loop, Vector sample, int axis) {
    const auto p      = Project2D(sample, axis);
    auto       a      = Project2D(points[loop.back()], axis);
    bool       inside = false;
    for (const auto index : loop) {
        const auto b = Project2D(points[index], axis);
        if ((a[1] > p[1]) != (b[1] > p[1])) {
            const auto turn = (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
            inside ^= (turn > 0) == (b[1] > a[1]);
        }
        a = b;
    }
    return inside;
}

}

/**
 * @brief Groups oppositely wound rims with the smallest containing outer contour.
 * @param mesh Private manifold branch after half-space deletion.
 * @param outward Unit normal toward discarded material.
 * @param resolution Length resolution used to choose stable cap diagonals.
 * @return True when all caps use the original boundary vertices and correct winding.
 * @throws TopologyException If an output polygon cannot be attached.
 * @throws std::domain_error If an interior hole lacks two valid connecting chords.
 */
bool CapSection(Mesh& mesh, Vector outward, double resolution) {
    /*
     * An incoming rim side and the previous side of its twin end at the
     * same vertex. Retain the occupied side for attribute transfer even
     * after the new faces consume the open halfedges.
     */
    std::vector<Vector>   points;
    std::vector<Halfedge> corners;
    std::vector<Contour>  loops;
    std::vector<double>   areas;
    std::vector<bool>     seen(mesh.HalfedgesSize());
    for (const auto first : mesh.Halfedges()) {
        if (!mesh.IsBoundary(first) || seen[first.Index()]) {
            continue;
        }
        auto&      ring   = loops.emplace_back();
        const auto anchor = Position(mesh, mesh.ToVertex(first));
        auto       side   = first;
        Vector     area(0);
        do {
            if (seen[side.Index()] || points.size() == std::numeric_limits<unsigned>::max()) {
                return false;
            }
            seen[side.Index()] = true;
            ring.push_back(static_cast<unsigned>(points.size()));
            points.push_back(Position(mesh, mesh.ToVertex(side)));
            corners.push_back(mesh.PrevHalfedge(mesh.OppositeHalfedge(side)));
            area +=
                glm::cross(Position(mesh, mesh.FromVertex(side)) - anchor, points.back() - anchor);
            side = mesh.NextHalfedge(side);
        } while (side != first);
        const double signedArea = glm::dot(outward, area);
        if (ring.size() < 3 || signedArea == 0 || !std::isfinite(signedArea)) {
            return false;
        }
        areas.push_back(signedArea);
    }

    /*
     * Each inward contour subtracts material from its immediate parent.
     * Positive contours nested in holes become separate caps in their own right.
     */
    const int                         axis = XOS::TS::Detail::ProjectionAxis(outward);
    std::vector<std::vector<Contour>> holes(loops.size());
    for (size_t i = 0; i < loops.size(); ++i) {
        if (areas[i] > 0) {
            continue;
        }
        size_t owner = loops.size();
        for (size_t j = 0; j < loops.size(); ++j) {
            if (areas[j] > -areas[i] && (owner == loops.size() || areas[j] < areas[owner]) &&
                Contains(points, loops[j], points[loops[i].front()], axis)) {
                owner = j;
            }
        }
        if (owner == loops.size()) {
            return false;
        }
        holes[owner].push_back(std::move(loops[i]));
    }

    /*
     * The cap inherits face data from a neighboring wall. Each corner
     * inherits the original chart value on its own side of a seam.
     */
    const Surface::Detail::ScopedRecycler fresh;
    std::vector<Vertex>                   ring;
    const auto                            attach = [&](const Contour& loop) {
        ring.clear();
        for (auto id : loop) {
            ring.push_back(mesh.ToVertex(corners[id]));
        }
        const auto donor = mesh.GetFace(corners[loop.front()]);
        const auto face  = mesh.AddFace(ring);
        if (!face.IsValid()) {
            return false;
        }
        mesh.CopyFaceCustomProperties(donor, face);
        auto side = mesh.GetHalfedge(face);
        for (auto id : loop) {
            if (mesh.ToVertex(side) != mesh.ToVertex(corners[id])) {
                return false;
            }
            mesh.CopyHalfedgeCustomProperties(corners[id], side);
            side = mesh.NextHalfedge(side);
        }
        /*
         * A split across two nearly collinear rim segments can round to a
         * sliver. Choose the cap diagonals at construction time using only
         * the new ring. Other faces never enter this tessellation.
         */
        if (loop.size() <= 3) {
            return true;
        }
        Vector low = points[loop.front()], high = low;
        for (auto id : loop) {
            low  = glm::min(low, points[id]);
            high = glm::max(high, points[id]);
        }
        const auto limit = glm::length(high - low) * std::numeric_limits<Scalar>::epsilon();
        return Surface::Detail::PartitionCap(mesh, face, std::max(resolution, limit));
    };
    for (size_t i = 0; i < loops.size(); ++i) {
        if (areas[i] < 0) {
            continue;
        }
        if (holes[i].empty()) {
            if (!attach(loops[i])) {
                return false;
            }
            continue;
        }
        for (const auto& part : XOS::TS::Detail::SplitBridges(
                 points, std::move(loops[i]), std::move(holes[i]), outward)) {
            if (!attach(part)) {
                return false;
            }
        }
    }
    return true;
}

}

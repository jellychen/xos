/**
 * @file density.cc
 * @brief Refines complete edge stars and interpolates corners separately on each UV chart.
 */

#include "operations.h"
#include "surface/mesh.h"

#include "surface/scoped-recycler.h"

#include <algorithm>
#include <numeric>

namespace XOS::TS::Sculpter::Detail {

namespace {

using namespace Surface;

/**
 * @brief Stores measurements on the original polygon before any of its sides are split.
 */
struct FacePlan {
    /**
     * @brief Persistent face and one representative corner for discrete properties.
     */
    Face     face_;
    Halfedge seed_;

    /**
     * @brief Geometric center, reference center and original oriented area.
     */
    glm::dvec3 point_{0.0}, base_{0.0}, area_{0.0};

    /**
     * @brief Mean vertex color, per-vertex UV, per-chart UV and mask.
     */
    glm::dvec3 color_{0.0};
    glm::dvec2 uv_{0.0}, corner_{0.0};
    double     mask_ = 0.0;
};

/**
 * @brief Tests the original edge against the local size threshold and all mirrored centers.
 * @param mesh Original surface.
 * @param edge Edge under consideration.
 * @param footprint Brush sample and density settings.
 * @return True if the unprotected side should be bisected.
 */
bool Eligible(const Mesh& mesh, Edge edge, const Footprint& footprint) {
    const auto& brush = footprint.brush_;
    if (brush.lock_boundary_ && mesh.IsBoundary(edge)) {
        return false;
    }
    const auto   side = mesh.GetHalfedge(edge, 0);
    const auto   a = mesh.FromVertex(side), b = mesh.ToVertex(side);
    const auto   p = Position(mesh, a), q = Position(mesh, b);
    const auto   midpoint = (p + q) * 0.5;
    const double size     = brush.detail_ > 0.0 ? brush.detail_ : 0.25 * brush.radius_;
    if (!(glm::length(q - p) > size)) {
        return false;
    }

    /*
     * Midpoint queries also reach a coarse edge whose two endpoints miss the footprint.
     */
    for (size_t i = 0; i < footprint.count_; ++i) {
        if (brush.connected_only_ && !(footprint.reachable_.Get(a.Index()) & (1u << i))) {
            continue;
        }
        if (footprint.Weight(midpoint, i) <= 0.0) {
            continue;
        }
        const auto mask = mesh.GetVertexProperty<float>("v:sculpt:mask");
        if (!(footprint.Freedom(mask ? mask[a] : 0.0) > 0.0) ||
            !(footprint.Freedom(mask ? mask[b] : 0.0) > 0.0)) {
            return false;
        }
        if (brush.front_faces_only_) {
            bool facing = false;
            for (auto h : {side, mesh.OppositeHalfedge(side)}) {
                if (!mesh.IsBoundary(h)) {
                    const auto from   = Position(mesh, mesh.FromVertex(h));
                    const auto normal = glm::cross(
                        Position(mesh, mesh.ToVertex(h)) - from,
                        Position(mesh, mesh.ToVertex(mesh.NextHalfedge(h))) - from);
                    facing |= glm::dot(normal * footprint.signs_[i], footprint.normal_) > 0;
                }
            }
            if (!facing) {
                continue;
            }
        }
        return true;
    }
    return false;
}

/**
 * @brief Computes mean properties using the corners on this side of every seam.
 * @param mesh Original unsplit polygons with a displacement reference.
 * @param face Incident face to refine.
 * @return Original area and means used by the new center.
 */
FacePlan MeasureFace(const Mesh& mesh, Face face) {
    FacePlan plan;
    plan.face_        = face;
    plan.seed_        = mesh.GetHalfedge(face);
    const auto base   = mesh.GetVertexProperty<Point>("v:sculpt:base");
    const auto mask   = mesh.GetVertexProperty<float>("v:sculpt:mask");
    const auto color  = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto uv     = mesh.GetVertexProperty<glm::vec2>("v:topo:uv");
    const auto corner = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    const auto origin = Position(mesh, mesh.ToVertex(plan.seed_));
    double     count  = 0.0;
    for (auto h : mesh.Halfedges(face)) {
        const auto  vertex    = mesh.ToVertex(h);
        const auto  point     = Position(mesh, vertex);
        const auto& reference = base[vertex];
        plan.point_ += point;
        plan.base_ += glm::dvec3(reference[0], reference[1], reference[2]);
        plan.area_ += glm::cross(Position(mesh, mesh.FromVertex(h)) - origin, point - origin);
        if (mask) {
            plan.mask_ += mask[vertex];
        }
        if (color) {
            plan.color_ += glm::dvec3(color[vertex]);
        }
        if (uv) {
            plan.uv_ += glm::dvec2(uv[vertex]);
        }
        if (corner) {
            plan.corner_ += glm::dvec2(corner[h]);
        }
        ++count;
    }
    plan.point_ /= count;
    plan.base_ /= count;
    plan.color_ /= count;
    plan.uv_ /= count;
    plan.corner_ /= count;
    plan.mask_ /= count;
    return plan;
}

/**
 * @brief Splits an entire polygon around its center only when all triangles keep their winding.
 * @param mesh Candidate with all required shared midpoints already inserted.
 * @param plan Precomputed center and chart values.
 * @param longestSquared Maximum squared side length of newly formed triangles.
 * @return False when the center fan leaves the polygon kernel.
 */
bool Fan(Mesh& mesh, const FacePlan& plan, double& longestSquared) {
    const auto& p      = plan.point_;
    const auto  center = mesh.AddVertex(p.x, p.y, p.z);
    const auto  stored = Position(mesh, center);
    for (auto h : mesh.Halfedges(plan.face_)) {
        const auto a   = Position(mesh, mesh.FromVertex(h)) - stored;
        const auto b   = Position(mesh, mesh.ToVertex(h)) - stored;
        longestSquared = std::max(longestSquared, glm::dot(a, a));
        if (!(glm::dot(glm::cross(a, b), plan.area_) > 0.0)) {
            return false;
        }
    }

    mesh.CopyVertexCustomProperties(mesh.ToVertex(plan.seed_), center);
    auto base = mesh.GetVertexProperty<Point>("v:sculpt:base");
    base.Set(center, Point(plan.base_.x, plan.base_.y, plan.base_.z));
    if (auto mask = mesh.GetVertexProperty<float>("v:sculpt:mask")) {
        mask.Set(center, static_cast<float>(plan.mask_));
    }
    if (auto color = mesh.GetVertexProperty<glm::vec3>("v:topo:color")) {
        color.Set(center, glm::vec3(plan.color_));
    }
    if (auto uv = mesh.GetVertexProperty<glm::vec2>("v:topo:uv")) {
        uv.Set(center, glm::vec2(plan.uv_));
    }

    /*
     * Each radial triangle inherits its original face group. Outgoing radial corners
     * use the original rim endpoint, while incoming corners use the chart center.
     */
    mesh.Split(plan.face_, center);
    auto corner = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : mesh.Halfedges(center)) {
        const auto face = mesh.GetFace(h);
        if (face != plan.face_) {
            mesh.CopyFaceCustomProperties(plan.face_, face);
        }
        const auto incoming = mesh.PrevHalfedge(h);
        mesh.CopyHalfedgeCustomProperties(mesh.PrevHalfedge(mesh.OppositeHalfedge(h)), h);
        mesh.CopyHalfedgeCustomProperties(plan.seed_, incoming);
        if (corner) {
            corner.Set(incoming, glm::vec2(plan.corner_));
        }
    }
    return true;
}

}

/**
 * @brief Refines one generation per sample with exactly one midpoint per original edge.
 * @param target Isolated mesh on which all topology changes are staged.
 * @param origin Original displacement reference before the first refinement.
 * @param footprint Reflected sphere union.
 * @return False for an invalid chart or fan. A valid empty selection is a no-op.
 */
bool Refine(Surface::Mesh& target, const Surface::Mesh& origin, Footprint& footprint) {
    /*
     * Only the first halfedge owns each split, including on mirrored boundaries.
     */
    std::vector<Edge> edges;
    for (const auto& candidate : footprint.candidates_) {
        for (auto side : target.Halfedges(candidate.first)) {
            const auto edge = target.GetEdge(side);
            if (side == target.GetHalfedge(edge, 0) && Eligible(target, edge, footprint)) {
                edges.push_back(edge);
            }
        }
    }
    if (edges.empty()) {
        return true;
    }
    std::sort(edges.begin(), edges.end());

    /*
     * Append-only slots keep the spatial permutation valid across refinement.
     * The displacement reference initially shares the origin's coordinate pages.
     */
    const Surface::Detail::ScopedRecycler scope(Surface::Detail::ScopedRecycler::Mode::Discard);
    auto                                  base = target.GetVertexProperty<Point>("v:sculpt:base");
    if (!base) {
        base = target.AddPositionReference("v:sculpt:base", origin);
        if (!base) {
            return false;
        }
    }
    std::vector<Face> faces;
    faces.reserve(2 * edges.size());
    for (auto edge : edges) {
        for (unsigned i = 0; i < 2; ++i) {
            const auto face = target.GetFace(edge, i);
            if (face.IsValid()) {
                faces.push_back(face);
            }
        }
    }

    /*
     * Plan all incident polygons first so symmetry and attribute averages do not depend
     * on which of the selected edges happens to be inserted first.
     */
    std::sort(faces.begin(), faces.end());
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    std::vector<FacePlan> plans;
    plans.reserve(faces.size());
    for (auto face : faces) {
        plans.push_back(MeasureFace(target, face));
    }
    auto mask = target.GetVertexProperty<float>("v:sculpt:mask");
    for (auto edge : edges) {
        const auto h = target.GetHalfedge(edge, 0);
        const auto a = target.FromVertex(h), b = target.ToVertex(h);
        Point      point, reference;
        for (int axis = 0; axis < 3; ++axis) {
            point[axis] = std::midpoint(target.GetPosition(a)[axis], target.GetPosition(b)[axis]);
            reference[axis] = std::midpoint(base[a][axis], base[b][axis]);
        }
        const auto vertex = target.AddVertex(point);
        target.InsertVertex(h, vertex);
        base.Set(vertex, reference);
        if (mask) {
            mask.Set(vertex, std::midpoint(mask[a], mask[b]));
        }
    }
    for (const auto& plan : plans) {
        if (!Fan(target, plan, footprint.longest_squared_)) {
            return false;
        }
    }
    /*
     * Splitting each complete incident star and fanning every affected polygon
     * preserves the original boundary loops without changing unrelated faces.
     */
    return true;
}

}

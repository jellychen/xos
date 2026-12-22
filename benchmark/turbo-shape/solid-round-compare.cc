/**
 * @file solid-round-compare.cc
 * @brief Compares independent cone, cylinder and box picks against pinned kernels.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmCone.h>
#include <SmCurve.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmPrimitiveCreation.h>
#include <SmShape.h>
#include <SmSolutionArray.h>
#include <SmTol.h>
#include <SmTopologySolver.h>
#include <SmVertex.h>
#else
#include <solid/solid.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numbers>

#ifdef TS_REFERENCE_SMLIB
namespace {
/**
 * @brief Evaluates the source curve and repeats SmApiFaceClosestPoint on each target face.
 * @param context SMLib allocator.
 * @param base Source box placement.
 * @param target Target box placement.
 * @param a Box width.
 * @param b Box depth.
 * @param h Box height.
 * @return True when all twelve distances could be measured.
 */
bool ReferenceEdges(
    SmContext&              context,
    const SmAxis2Placement& base,
    const SmAxis2Placement& target,
    double                  a,
    double                  b,
    double                  h) {
    std::unique_ptr<SmBrep> left(new (context) SmBrep()), right(new (context) SmBrep());
    if (SmPrimitiveCreation(left->GetInfiniteRegion()).CreateBox(a, b, h, base) != SM_SUCCESS ||
        SmPrimitiveCreation(right->GetInfiniteRegion()).CreateBox(a, b, h, target) != SM_SUCCESS) {
        return false;
    }
    SmTArray<SmEdge*> edges;
    SmTArray<SmFace*> faces;
    left->GetEdges(edges);
    right->GetFaces(faces);
    std::array<std::pair<unsigned, double>, 12> hits;
    if (edges.GetSize() != hits.size() || faces.GetSize() != 6) {
        return false;
    }
    for (unsigned i = 0; i < hits.size(); ++i) {
        const auto* edge = edges[i];
        SmPoint3d   p;
        if (edge->GetCurve()->EvaluatePoint(edge->GetInterval().GetMid(), p) != SM_SUCCESS) {
            return false;
        }
        unsigned mask = 0;
        for (const auto* vertex : {edge->GetStartVertex(), edge->GetEndVertex()}) {
            const auto d = vertex->GetPoint() - base.GetOriginRef();
            mask |= 1u << ((d.x > 0.) + 2 * (d.y > 0.) + 4 * (d.z > 0.));
        }
        double best = 1.e20;
        for (unsigned j = 0; j < faces.GetSize(); ++j) {
            SmTArray<SmBrep*>   none;
            SmTArray<SmVertex*> vertices;
            SmTArray<SmEdge*>   curves;
            SmTArray<SmFace*>   one;
            one.SetSize(1);
            one[0] = faces[j];
            SmShape shape(none, one, curves, vertices);
            shape.SetContext(faces[j]->GetContext());
            SmSolutionArray solutions;
            if (SmTopologySolver::ShapePointSolve(
                    &shape,
                    p,
                    SM_SO_MINIMIZE,
                    SM_SR_SINGLE,
                    SmTol::GetZoneTol3d(faces[j]),
                    1.e40,
                    nullptr,
                    solutions) != SM_SUCCESS ||
                !solutions.GetSize()) {
                return false;
            }
            best = std::min(best, solutions[0].m_vStart.m_dSolutionValue);
        }
        hits[i] = {mask, best};
    }
    std::ranges::sort(hits);
    for (const auto& [mask, d] : hits) {
        std::cout << mask << ' ' << d << ' ';
    }
    std::cout << '\n';
    return true;
}
}
#else
namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Pairs box edges by their two corner masks and measures every midpoint.
 * @param origin Lower corner of the source box.
 * @param size Dimensions of the source box.
 * @param offset Translation from the source corner to the second box.
 * @return True when all edges yield finite distances.
 */
bool BoxPicks(glm::dvec3 origin, glm::dvec3 size, glm::dvec3 offset) {
    const auto      body = Box(size, origin);
    const BodyQuery source(body), target(Box(size, origin + offset));
    if (!source || !target || !body.Shell().IsClosedManifold()) {
        return false;
    }
    std::array<std::pair<unsigned, double>, 12> hits;
    if (body.Shell().edges_.size() != hits.size()) {
        return false;
    }
    for (std::size_t i = 0; i < hits.size(); ++i) {
        const auto ends = body.EdgeVertices(i);
        const auto d    = source.EdgeMiddleOffset(i, target);
        if (!ends || !d) {
            return false;
        }
        unsigned mask = 0;
        for (auto id : {ends->x, ends->y}) {
            const auto p = body.Shell().vertices_[id] - origin;
            mask |= 1u << ((p.x > 0.) + 2 * (p.y > 0.) + 4 * (p.z > 0.));
        }
        hits[i] = {mask, *d};
    }
    std::ranges::sort(hits);
    for (const auto& [mask, d] : hits) {
        std::cout << mask << ' ' << d << ' ';
    }
    std::cout << '\n';
    return true;
}

/**
 * @brief Checks mesh, rim and center picks for each half of a cylinder.
 * @param center Base center.
 * @param radius Wall radius.
 * @param height Wall height.
 * @return True if all picks identify the intended wall.
 */
bool CylinderPicks(glm::dvec3 center, double radius, double height) {
    const auto      body = Cylinder(radius, height, PlaneForm{center});
    const BodyQuery query(body);
    const auto      mesh   = body.Triangulate(std::min(radius, height) * .002, center);
    const auto      bottom = query.CylinderEndAt(center);
    const auto      top    = query.CylinderEndAt(center + glm::dvec3(0., 0., height));
    if (!mesh || !bottom || !top || !body.Shell().IsClosedManifold()) {
        return false;
    }
    for (auto face : {2u, 3u}) {
        const auto rims   = query.CylinderBetweenRims(face);
        const auto facets = query.MeshCylinder(mesh, face);
        const auto pick   = query.CylinderFaceAt(
            center + glm::dvec3(0., face == 2 ? radius : -radius, height * .5), &mesh);
        for (const auto& wall : {rims, facets, pick}) {
            if (!wall || wall->internal_ || wall->radius_ != radius ||
                glm::distance(wall->range_, glm::dvec2(0., height)) >
                    std::max(1.e-8, height * 1.e-6)) {
                return false;
            }
        }
    }
    for (const auto& wall : {bottom, top}) {
        std::cout << wall->axis_.z << ' ' << wall->radius_ << ' '
                  << wall->axis_point_.z + wall->range_.x << ' '
                  << wall->axis_point_.z + wall->range_.y << ' ' << wall->internal_ << ' ';
    }
    std::cout << '\n';
    return true;
}
}
#endif

/**
 * @brief Reads a primitive tag followed by twelve model parameters per record.
 * @return Nonzero for any incomplete record or unresolved pick.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#endif
    unsigned kind;
    while (std::cin >> kind) {
        double x, y, z, a, b, h, ux, uy, uz, vx, vy, vz;
        if (!(std::cin >> x >> y >> z >> a >> b >> h >> ux >> uy >> uz >> vx >> vy >> vz)) {
            return 1;
        }
#ifdef TS_REFERENCE_SMLIB
        if (kind == 0) {
            const SmAxis2Placement start(x, y, z, 1., 0., 0., 0., 1., 0.);
            const SmAxis2Placement target(x + ux, y + uy, z + uz, 1., 0., 0., 0., 1., 0.);
            if (!ReferenceEdges(context, start, target, a, b, h)) {
                return 8;
            }
            continue;
        }
        const SmAxis2Placement frame(x, y, z, ux, uy, uz, vx, vy, vz);
        SmCone*                raw    = nullptr;
        const auto             status = SmCone::CreateCanonical(context, frame, a, b, h, raw);
        const std::unique_ptr<SmCone> cone(raw);
        if (kind != 2 || status != SM_SUCCESS || !cone) {
            return 2;
        }
        SmPoint3d        apex;
        SmBoolean        cylinder;
        double           parameter, radius, degrees;
        SmAxis2Placement position;
        if (cone->GetApex(cylinder, apex, parameter) != SM_SUCCESS || cylinder ||
            cone->GetCanonical(position, radius, degrees) != SM_SUCCESS) {
            return 3;
        }
        const auto axis  = position.GetZAxis();
        const auto sense = degrees > 0. ? 1. : -1.;
        std::cout << apex.x << ' ' << apex.y << ' ' << apex.z << ' ' << sense * axis.x << ' '
                  << sense * axis.y << ' ' << sense * axis.z << ' '
                  << std::abs(degrees * std::numbers::pi / 180.) << '\n';
#else
        const glm::dvec3 origin(x, y, z);
        if (kind == 0) {
            if (!BoxPicks(origin, {a, b, h}, {ux, uy, uz})) {
                return 4;
            }
            continue;
        }
        if (kind == 1) {
            if (!CylinderPicks(origin, a, h)) {
                return 5;
            }
            continue;
        }
        const auto body = Frustum(
            a,
            b,
            h,
            PlaneForm{
                origin, {ux, uy, uz},
                 {vx, vy, vz}
        });
        const BodyQuery query(body);
        if (kind != 2 || !body || !body.Shell().IsClosedManifold()) {
            return 6;
        }
        for (auto face : {2u, 3u}) {
            const auto pick = query.ConeFace(face);
            if (!pick) {
                return 7;
            }
            const auto& wall = pick->first;
            const auto  line = SurfaceAxis(query.FaceSurface(face));
            if (!line || line->origin_ != wall.axis_point_ || line->direction_ != wall.axis_) {
                return 9;
            }
            const auto p = wall.axis_point_, axis = wall.axis_;
            std::cout << p.x << ' ' << p.y << ' ' << p.z << ' ' << axis.x << ' ' << axis.y << ' '
                      << axis.z << ' ' << pick->second << ' ' << wall.radius_ << ' '
                      << wall.range_.x << ' ' << wall.range_.y << ' ' << wall.internal_ << ' ';
        }
        std::cout << '\n';
#endif
    }
    return !std::cin.eof() || !std::cout.flush();
}

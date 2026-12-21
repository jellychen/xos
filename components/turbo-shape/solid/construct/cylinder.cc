/**
 * @file cylinder.cc
 * @brief Builds cylinders, tubes and frustums with exact charts and no support edges.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "solid/topo/body.h"

#include <array>
#include <span>
#include <utility>
#include <vector>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Joins pairs of semicylinders to two planar caps with distinct rim edges.
 * @param bore Radius of the inner wall or zero for a full cylinder.
 * @param radius Positive radial distance in model units.
 * @param topRadius Positive outer radius on the upper cap.
 * @param height Positive axial extent.
 * @param base Orthonormal frame of the lower cap.
 * @return Verified cylinder or an empty body on invalid input or failed checks.
 */
Body MakeRoundBody(
    double           bore,
    double           radius,
    double           topRadius,
    double           height,
    const PlaneForm& base) {
    const auto left  = Surface::FrustumPatch(base, radius, topRadius, height, {0., 2.});
    const auto right = Surface::FrustumPatch(base, radius, topRadius, height, {2., 4.});
    if (!left || !right) {
        return {};
    }
    auto top = base;
    top.origin_ += height * left.LinearSupport()->z_;
    const auto                offset = radius * base.du_;
    const auto                upper  = topRadius * base.du_;
    std::array<glm::dvec3, 8> points{
        base.origin_ + offset, base.origin_ - offset, top.origin_ + upper, top.origin_ - upper};

    /*
     * Each pair of rim arcs has the same two vertices. The two wall charts
     * reference distinct arcs while sharing the two straight generators.
     */
    std::array<TrimmedFace, 6> faces{
        TrimmedFace{Surface::Plane(base),  true,       {1, 0}, {},       {1, 2}},
        TrimmedFace{ Surface::Plane(top), false,       {2, 3}, {},       {3, 4}},
        TrimmedFace{                left, false, {0, 1, 3, 2}, {}, {1, 5, 3, 6}},
        TrimmedFace{               right, false, {1, 0, 2, 3}, {}, {2, 6, 4, 5}}
    };
    if (bore > 0.) {
        const auto inner = bore * base.du_;
        points[4]        = base.origin_ + inner;
        points[5]        = base.origin_ - inner;
        points[6]        = top.origin_ + inner;
        points[7]        = top.origin_ - inner;

        /*
         * The bore uses the same native angular and axial directions. Reverse
         * the interior face senses and each incidence cycle together.
         */
        faces[0].holes_ = {
            {4, 5}
        };
        faces[0].edge_ids_.insert(faces[0].edge_ids_.end(), {7, 8});
        faces[1].holes_ = {
            {7, 6}
        };
        faces[1].edge_ids_.insert(faces[1].edge_ids_.end(), {9, 10});
        const auto innerLeft  = Surface::CylinderPatch(base, bore, {0., 2.}, {0., height});
        const auto innerRight = Surface::CylinderPatch(base, bore, {2., 4.}, {0., height});
        faces[4]              = {
            innerLeft, true, {4, 6, 7, 5},
              {},
              {12, 9, 11, 7}
        };
        faces[5] = {
            innerRight, true, {5, 7, 6, 4},
              {},
              {11, 10, 12, 8}
        };
        if (!faces[4].surface_ || !faces[5].surface_) {
            return {};
        }
    }

    const unsigned         count = bore > 0. ? 8 : 4;
    std::vector<CurveEdge> arcs;
    arcs.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        const double   level = i % 4 < 2 ? 0. : height;
        const unsigned wall  = 2 + 2 * (i / 4) + i % 2;
        auto           rim   = faces[wall].surface_.IsoCurveChecked(1, level);
        if (!rim) {
            return {};
        }
        arcs.push_back({
            {i, i ^ 1u},
            std::move(*rim), i + 1 + 2 * (i / 4)
        });
    }
    return Body::FromPatches(
        std::span(points).first(count), std::span(faces).first(2 + count / 2), arcs);
}
}

/**
 * @brief Builds a full cylinder with two distinct arcs on each cap.
 * @param radius Positive radial distance.
 * @param height Positive axial length.
 * @param base Orthonormal lower frame.
 * @return Validated cylinder or failure.
 */
Body Cylinder(double radius, double height, const PlaneForm& base) {
    return MakeRoundBody(0., radius, radius, height, base);
}

/**
 * @brief Joins circular caps of different radii with two exact tapered charts.
 * @param radius Positive base radius.
 * @param topRadius Positive opposite radius.
 * @param height Positive axial length.
 * @param base Orthonormal lower frame.
 * @return Validated frustum or failure.
 */
Body Frustum(double radius, double topRadius, double height, const PlaneForm& base) {
    return MakeRoundBody(0., radius, topRadius, height, base);
}

/**
 * @brief Builds an annular extrusion without subtracting coincident cap planes.
 * @param outerRadius Positive exterior radius.
 * @param innerRadius Positive bore radius smaller than the exterior radius.
 * @param height Positive axial length.
 * @param base Orthonormal lower frame.
 * @return Validated tube or failure.
 */
Body Tube(double outerRadius, double innerRadius, double height, const PlaneForm& base) {
    if (!(innerRadius > 0. && innerRadius < outerRadius)) {
        return {};
    }
    return MakeRoundBody(innerRadius, outerRadius, outerRadius, height, base);
}

}

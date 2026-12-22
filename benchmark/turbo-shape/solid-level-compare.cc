/**
 * @file solid-level-compare.cc
 * @brief Replays directional solid measurements on polyhedra and native SMLib boxes.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmExtent3d.h>
#include <SmPrimitiveCreation.h>
#else
#include <solid/solid.h>
#endif

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>

namespace {
#ifdef TS_REFERENCE_SMLIB
using Point = SmVector3d;

/**
 * @brief Transforms an independently constructed box by the full SMLib matrix.
 * @param origin Lower corner of the box.
 * @param size Positive dimensions.
 * @param at Measurement origin.
 * @param x First plane axis.
 * @param y Second plane axis.
 * @param span Receives the tight transformed Z limits.
 * @return True if every reference operation succeeded.
 */
bool Measure(Point origin, Point size, Point at, Point x, Point y, double (&span)[2]) {
    SmContext               context;
    std::unique_ptr<SmBrep> body(new (context) SmBrep());
    SmPrimitiveCreation     create(body->GetInfiniteRegion());
    SmAxis2Placement        place(origin.x, origin.y, origin.z, 1., 0., 0., 0., 1., 0.);
    if (create.CreateBox(size.x, size.y, size.z, place) != SM_SUCCESS ||
        x.Unitize() != SM_SUCCESS) {
        return false;
    }
    Point n = x * y;
    if (n.Unitize() != SM_SUCCESS) {
        return false;
    }
    y                         = n * x;
    const double matrix[4][4] = {
        {       x.x,        y.x,        n.x, 0.},
        {       x.y,        y.y,        n.y, 0.},
        {       x.z,        y.z,        n.z, 0.},
        {-at.Dot(x), -at.Dot(y), -at.Dot(n), 1.}
    };
    SmExtent3d box;
    if (body->Transform(matrix) != SM_SUCCESS ||
        body->CalculateTightBoundingBox(box) != SM_SUCCESS || !body->IsManifoldSolid()) {
        return false;
    }
    span[0] = box.GetMin().z;
    span[1] = box.GetMax().z;
    return true;
}
#else
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Tests singular frames, strict cutoffs, opposing normals and unsupported trims.
 * @return True when queries preserve the original shell and the required refusal behavior.
 */
bool CheckLevels() {
    const BodyQuery empty(Body{}), box(Box(Point(2.))), round(Cylinder(1., 2.));
    const PlaneForm plane{};
    const PlaneForm singular{
        {},
        {1., 0., 0.},
        {2., 0., 0.}
    };
    const auto  nan   = std::numeric_limits<double>::quiet_NaN();
    const auto  below = std::nextafter(2., 0.);
    const auto  above = std::nextafter(2., 3.);
    const Point up(0., 0., 1.);
    if (box.PullSideFacts({}, {}, 1.) || box.FacesOnPullPlane({}, up, -1.) ||
        round.PullSideFacts({}, up, 0.) || empty.FacesOnPullPlane({}, up, 0.)) {
        return false;
    }
    return !empty.LevelsAlong(plane) && !box.LevelsAlong(singular) && !box.BoxLevels(singular) &&
           !box.LevelsAlongDirection({}, {}) && !box.ReachPast({}, {}) &&
           !box.ReachesPastPlane(plane, nan) && !box.LevelsAlongDirection({}, {nan, 0., 1.}) &&
           !round.LevelsAlong(plane) && !round.BoxLevels(plane) &&
           !box.LevelsAlongDirection({}, {0., 0., 1.e-9}) &&
           box.ReachesPastPlane(plane, below) == true && box.ReachesPastPlane(plane, 2.) == false &&
           box.ReachesPastPlane(plane, above) == false &&
           box.LevelsAlongDirection({}, {0., 0., -1.}) == glm::dvec2(-2., 0.) &&
           box.ReachPast({0., 0., 3.}, {0., 0., 1.}) == 0.;
}
#endif
}

/**
 * @brief Reads the shared polygon and plane corpus, retaining full double precision.
 * @return Zero when all requested measurements are valid.
 */
int main() {
    std::cout << std::setprecision(17);
#ifndef TS_REFERENCE_SMLIB
    if (!CheckLevels()) {
        return 1;
    }
#endif
    unsigned count;
    while (std::cin >> count) {
        double z, height, cutoff;
        if (!(std::cin >> z >> height) || count < 2 || count > 256) {
            return 2;
        }
#ifdef TS_REFERENCE_SMLIB
        Point origin(0., 0., z), size(0., 0., height);
        if (count != 2 || !(std::cin >> origin.x >> origin.y >> size.x >> size.y)) {
            return 2;
        }
#else
        Region profile;
        profile.frame_.origin_.z = z;
        profile.outer_.resize(count);
        for (auto& p : profile.outer_) {
            std::cin >> p.x >> p.y;
        }
        const auto body = count == 2
                              ? Box(Point(profile.outer_[1], height), Point(profile.outer_[0], z))
                              : Extrude(profile, height);
        if (!body || !body.Check() || !body.Shell().IsClosedManifold()) {
            return 3;
        }
        const BodyQuery query(body);
#endif
        Point at, dir, x, y;
        if (!(std::cin >> at.x >> at.y >> at.z >> dir.x >> dir.y >> dir.z >> cutoff >> x.x >> x.y >>
              x.z >> y.x >> y.y >> y.z)) {
            return 2;
        }
#ifdef TS_REFERENCE_SMLIB
        double levels[2], section[2];
        Point  unit, a, b;
        if (!Measure(origin, size, at, x, y, levels) ||
            dir.MakeUnitOrthoVectors(nullptr, unit, a, b) != SM_SUCCESS ||
            !Measure(origin, size, at, a, b, section)) {
            return 4;
        }
        std::cout << levels[0] << ' ' << levels[1] << ' ' << std::max(section[1], 0.) << '\n';
#else
        const PlaneForm plane{at, x, y};
        const auto      span     = query.LevelsAlong(plane);
        const auto      directed = query.LevelsAlongDirection(at, dir);
        const auto      bounds   = query.BoxLevels(plane);
        const auto      past     = query.ReachesPastPlane(plane, cutoff);
        const auto      reach    = query.ReachPast(at, dir);
        if (!span || !directed || !bounds || !past || !reach || !body.Shell().IsClosedManifold()) {
            return 4;
        }
        std::cout << span->x << ' ' << span->y << ' ' << bounds->x << ' ' << bounds->y << ' '
                  << *reach << ' ' << *past << ' ' << directed->x << ' ' << directed->y;
        const auto match = query.FacesOnPullPlane(at, dir, 1.e-7);
        const auto facts = query.PullSideFacts(at, dir, 1.e-7);
        if (!match || !facts || facts->size() != body.Shell().faces_.size()) {
            return 5;
        }
        std::cout << ' ' << match->count_ << ' ' << match->along_ << ' ' << match->against_ << ' '
                  << facts->size();
        for (const auto& f : *facts) {
            if (f.plane_ >= facts->size() || (*facts)[f.plane_].plane_ != f.plane_) {
                return 6;
            }
            const auto group = std::ranges::count(*facts, f.plane_, &PullFace::plane_);
            std::cout << ' ' << int(f.lie_) << ' ' << f.overhang_ << ' ' << group << ' '
                      << f.normal_angles_.x << ' ' << f.normal_angles_.y;
        }
        std::cout << '\n';
#endif
    }
    return std::cin.eof() && std::cout.flush() ? 0 : 2;
}

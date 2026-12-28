/**
 * @file roll-station-capture.h
 * @brief Observes a regular prediction immediately before native refinement.
 */

#ifndef TS_TEST_SOLID_ROLL_STATION_CAPTURE_H
#define TS_TEST_SOLID_ROLL_STATION_CAPTURE_H

#include <cstdio>

#include <SmCone.h>
#include <SmSurfaceIntersector.h>

namespace {

/**
 * @brief Records all attempts including rejected steps, excluding tangency restarts.
 * @param a First surface.
 * @param b Second surface.
 * @param previous Previous station, possibly shared by several attempts.
 * @param step Unclipped trial distance.
 * @param clipped Actual distance.
 * @param u First predicted parameter.
 * @param v Second predicted parameter.
 */
void CaptureStation(
    const SmSurface& a,
    const SmSurface& b,
    auto&            previous,
    double           step,
    double           clipped,
    const SmPoint2d& u,
    const SmPoint2d& v) {
    const auto* first  = dynamic_cast<const SmCone*>(&a);
    const auto* second = dynamic_cast<const SmCone*>(&b);
    if (!first || !second || previous.PointType() != SM_IP_CROSSING) {
        return;
    }
    std::fprintf(
        stderr, "regular %.17g %.17g %.17g |", first->GetBotRadius(), second->GetBotRadius(), step);
    for (int i = 0; i < 2; ++i) {
        const auto& p = previous.UVPos(i);
        const auto& d = previous.UVDeriv(i);
        std::fprintf(stderr, " %.17g %.17g %.17g %.17g", p.x, p.y, d.x, d.y);
    }
    const auto& p = previous.CrvPos();
    const auto& d = previous.CrvDeriv();
    std::fprintf(stderr, " %.17g %.17g %.17g %.17g %.17g %.17g", p.x, p.y, p.z, d.x, d.y, d.z);
    std::fprintf(stderr, " %.17g %.17g %.17g %.17g %.17g\n", clipped, u.x, u.y, v.x, v.y);
}

}

#endif

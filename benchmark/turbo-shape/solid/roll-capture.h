/**
 * @file roll-capture.h
 * @brief Observes both ends of the sphere path and its two contact lines.
 */

#ifndef TS_TEST_SOLID_ROLL_CAPTURE_H
#define TS_TEST_SOLID_ROLL_CAPTURE_H

#include "pair-capture.h"
#include "roll-samples.h"

namespace {

/**
 * @brief Records the original step before extrapolation for each of two unit charts.
 * @param previous Previously accepted intersection point.
 * @param candidate Incoming corrected intersection point.
 * @param domains Native bounds for the two rolls.
 */
void CaptureStep(auto& previous, auto& candidate, const auto& domains) {
    std::fprintf(stderr, "uv");
    for (unsigned j = 0; j < 2; ++j) {
        const auto& box = domains[j];
        if (box.GetMin().x != 0. || box.GetMin().y != 0. || box.GetMax().x != 1. ||
            box.GetMax().y != 1.) {
            std::abort();
        }
        const auto& a = previous.UVPos(j);
        const auto& b = candidate.UVPos(j);
        std::fprintf(stderr, " %.17g %.17g %.17g %.17g", a.x, a.y, b.x, b.y);
    }
    std::fprintf(stderr, "\n");
}

/**
 * @brief Emits the native inputs of a quarter roll before it is extended or fitted.
 * @param start First center.
 * @param end Last center.
 * @param a First point on the first rail.
 * @param b Last point on the first rail.
 * @param c First point on the other rail.
 * @param d Last point on the other rail.
 * @param factor Relative extension at each end.
 * @param before Whether the start is extended.
 * @param after Whether the end is extended.
 */
void CaptureRails(
    const SmPoint3d& start,
    const SmPoint3d& end,
    const SmPoint3d& a,
    const SmPoint3d& b,
    const SmPoint3d& c,
    const SmPoint3d& d,
    double           factor,
    bool             before,
    bool             after) {
    if (factor != .5 || !before || !after) {
        std::abort();
    }
    std::fprintf(stderr, "roll");
    for (const auto* point : {&start, &end, &a, &b, &c, &d}) {
        std::fprintf(stderr, " %.17g %.17g %.17g", point->x, point->y, point->z);
    }
    std::fprintf(stderr, " |");
}

/**
 * @brief Captures the chart built by the native algorithm on the same line.
 * @param surface Finished original cylinder.
 */
void CaptureRoll(const SmSurface& surface) {
    PairCapture::WriteSupport(surface);
    SampleRoll([&](double u, double v) {
        SmPoint3d p;
        if (surface.EvaluatePoint(SmPoint2d(u, v), p) != SM_SUCCESS) {
            std::abort();
        }
        std::fprintf(stderr, " %.17g %.17g %.17g", p.x, p.y, p.z);
    });
    std::fprintf(stderr, "\n");
}

}

#endif

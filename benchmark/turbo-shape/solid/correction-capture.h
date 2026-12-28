/**
 * @file correction-capture.h
 * @brief Observes the original boundary-correction stages in a temporary SMLib build.
 */

#ifndef TS_TEST_SOLID_CORRECTION_CAPTURE_H
#define TS_TEST_SOLID_CORRECTION_CAPTURE_H

#include <cstdio>

namespace {

/**
 * @brief Writes input parameters separately from all measures returned by the native solver.
 * @param a First seed.
 * @param b Second seed.
 * @param normal Initial plane normal, before the second normalization.
 * @param limit Allowed point separation.
 * @param initial Measured input separation.
 * @param section Whether the section solve returned a candidate.
 * @param middle Distance retained after section correction.
 * @param common Whether the full-domain normal solve returned a candidate.
 * @param u Retained UV on the first surface.
 * @param v Retained UV on the second surface.
 * @param distance Measured final gap.
 * @param accepted Actual success flag of the native solver.
 */
void CaptureCorrection(
    const auto& a,
    const auto& b,
    const auto& normal,
    double      limit,
    double      initial,
    bool        section,
    double      middle,
    bool        common,
    const auto& u,
    const auto& v,
    double      distance,
    bool        accepted) {
    std::fprintf(
        stderr,
        "gap %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g | %.17g %d %.17g %d %.17g %.17g %.17g "
        "%.17g %.17g %d\n",
        a.x,
        a.y,
        b.x,
        b.y,
        normal.x,
        normal.y,
        normal.z,
        limit,
        initial,
        int(section),
        middle,
        int(common),
        u.x,
        u.y,
        v.x,
        v.y,
        distance,
        int(accepted));
}

}

#endif

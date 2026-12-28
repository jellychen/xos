/**
 * @file roll-step-capture.h
 * @brief Records a prescribed normal-plane candidate before the gap correction.
 */

#ifndef TS_TEST_SOLID_ROLL_STEP_CAPTURE_H
#define TS_TEST_SOLID_ROLL_STEP_CAPTURE_H

#include <cstdio>

#include <SmCone.h>
#include <SmPlane.h>

namespace {

/**
 * @brief Observes one original four-parameter solve on two bounded rolls.
 * @param first First input surface.
 * @param second Second input surface.
 * @param normal Previous tangent or null on a steepest descent call.
 * @param anchor Source of the section origin.
 * @param tolerance Native final gap tolerance.
 * @param a First predicted UV pair.
 * @param b Second predicted UV pair.
 * @param plane Constructed reference section.
 * @param found Original Newton result.
 * @param solution Candidate parameters when found.
 */
void CaptureNewton(
    const SmSurface&        first,
    const SmSurface&        second,
    const SmVector3d*       normal,
    int                     anchor,
    double                  tolerance,
    const SmPoint2d&        a,
    const SmPoint2d&        b,
    const SmPlane&          plane,
    bool                    found,
    const SmTArray<double>& solution) {
    const auto* cylinder = dynamic_cast<const SmCone*>(&first);
    if (!normal || !cylinder || !dynamic_cast<const SmCone*>(&second)) {
        return;
    }
    const auto number = [](double v) { std::fprintf(stderr, " %.17g", v); };
    const auto vector = [&](const auto& v) {
        number(v.x);
        number(v.y);
        number(v.z);
    };
    std::fprintf(stderr, "newton %d", anchor);
    number(tolerance);
    number(cylinder->GetBotRadius());
    vector(*normal);
    number(a.x);
    number(a.y);
    number(b.x);
    number(b.y);
    std::fprintf(stderr, " |");
    vector(plane.GetPosition().GetOrigin());
    vector(plane.GetPosition().GetZAxis());
    number(found);
    if (found) {
        for (int j = 0; j < 4; ++j) {
            number(solution[j]);
        }
    }
    std::fprintf(stderr, "\n");
}

}

#endif

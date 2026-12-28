/**
 * @file pair-capture.h
 * @brief Records the two original analytical placements and the native solver response.
 */

#ifndef TS_TEST_SOLID_PAIR_CAPTURE_H
#define TS_TEST_SOLID_PAIR_CAPTURE_H

#include <cstdio>
#include <cstdlib>

#include <nurbs.h>
#include <SmCone.h>
#include <SmEllipse.h>
#include <SmSolutionArray.h>

namespace {

/**
 * @brief Observes the existing polar curve without rebuilding it or editing either reference
 * surface.
 */
class PairCapture : public SmSurfOfRevolution {
public:

    /**
     * @brief Writes replay inputs before a delimiter and the reference result after it.
     * @param first First fillet surface.
     * @param second Second fillet surface.
     * @param boxA Bounds of the first native search.
     * @param other Bounds of the second search.
     * @param found Whether the search returned an answer.
     * @param answer Native solution, read only when found.
     */
    static void Write(
        const SmSurface&  first,
        const SmSurface&  second,
        const SmExtent2d& boxA,
        const SmExtent2d& other,
        bool              found,
        const SmSolution& answer) {
        std::fprintf(stderr, "pair");
        for (int side = 0; side < 2; ++side) {
            const auto& box  = side ? other : boxA;
            const auto  seed = box.Evaluate(.5, .5);
            std::fprintf(
                stderr,
                " %.17g %.17g %.17g %.17g %.17g %.17g",
                box.GetMin().x,
                box.GetMin().y,
                box.GetMax().x,
                box.GetMax().y,
                seed.x,
                seed.y);
            WriteSupport(side ? second : first);
        }
        std::fprintf(stderr, " | %d", int(found));
        if (found) {
            for (int j = 0; j < 4; ++j) {
                std::fprintf(stderr, " %.17g", answer.m_vStart[j]);
            }
            std::fprintf(stderr, " %.17g", answer.m_vStart.m_dSolutionValue);
        }
        std::fprintf(stderr, "\n");
    }

    /**
     * @brief Records the analytic and rational views of one completed native roll.
     * @param surface Native cylindrical fillet with a single quadratic span.
     */
    static void WriteSupport(const SmSurface& surface) {
        const auto& patch = dynamic_cast<const SmCone&>(surface);
        if (patch.GetNumberControlPoints(SM_SP_U) != 2 ||
            patch.GetNumberControlPoints(SM_SP_V) != 3) {
            std::abort();
        }
        for (unsigned j = 0; j < 3; ++j) {
            for (unsigned i = 0; i < 2; ++i) {
                SmPoint3d p;
                double    w;
                if (patch.GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, j, p, w) != SM_SUCCESS) {
                    std::abort();
                }
                std::fprintf(stderr, " %.17g %.17g %.17g %.17g", p.x, p.y, p.z, w);
            }
        }
        const auto& cone  = patch;
        const auto* curve = (cone.*(&PairCapture::m_vPolarConverter)).GetCurve();
        if (!curve) {
            std::abort();
        }
        const auto& arc    = *curve;
        const auto  vector = [](const auto& v) {
            std::fprintf(stderr, " %.17g %.17g %.17g", v.x, v.y, v.z);
        };
        SmAxis2Placement axes;
        double           radius, slope;
        SmBoolean        swap, reverse;
        if (cone.GetCanonical(axes, radius, slope, &swap, &reverse) != SM_SUCCESS || !swap) {
            std::abort();
        }
        vector(axes.GetOrigin());
        vector(axes.GetXAxis());
        vector(axes.GetYAxis());
        vector(axes.GetZAxis());
        std::fprintf(
            stderr,
            " %.17g %.17g %d %.17g %.17g %.17g %.17g",
            radius,
            slope,
            int(reverse),
            cone.GetGeneratorStartParam(),
            cone.GetGeneratorEndParam(),
            cone.GetStartAngleDeg(),
            cone.GetEndAngleDeg());
        vector(arc.GetPosition().GetOrigin());
        vector(arc.GetPosition().GetXAxis());
        vector(arc.GetPosition().GetYAxis());
        std::fprintf(
            stderr,
            " %.17g %.17g %d %.17g %.17g",
            arc.GetXRadius(),
            arc.GetYRadius(),
            int(arc.GetInsideOut()),
            arc.GetSTEPInterval().GetMin(),
            arc.GetSTEPInterval().GetMax());
        const auto* raw = arc.GetGwNurbPointer();
        if (!raw || raw->pol->n != 2) {
            std::abort();
        }
        for (int i = 0; i < 3; ++i) {
            const auto& p = raw->pol->Pw[i];
            vector(p);
            std::fprintf(stderr, " %.17g", p.w);
        }
    }
};
}

#endif

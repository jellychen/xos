/**
 * @file smlib-rails.h
 * @brief Observes the two sides of the SMLib linear fillet construction in a test process.
 */

#ifndef TS_TEST_SOLID_SMLIB_RAILS_H
#define TS_TEST_SOLID_SMLIB_RAILS_H

#include <SmBSplineSurface.h>
#include <cstdio>
#include <stdexcept>

namespace {
/**
 * @brief Records the intersection parameters and zero-offset first derivatives before lifting.
 * @param points Trace stations in marching order after span balancing.
 * @param supports Original faces with both offsets reset.
 */
void CaptureContacts(const auto& points, SmSurface* const* supports) {
    std::fprintf(stderr, "contacts %zu", std::size_t(points.GetSize()));
    for (unsigned i = 0; i < points.GetSize(); ++i) {
        auto& station = *points[i];
        std::fprintf(stderr, " %.17g", station.m_dCurveParameter);
        for (unsigned r = 0; r < 2; ++r) {
            SmPoint3d  p;
            SmVector3d a, b;
            if (supports[r]->Evaluate1stDerivatives(station.UVPos(r), TRUE, TRUE, p, a, b) !=
                SM_SUCCESS) {
                throw std::runtime_error("contact evaluation");
            }
            const auto v = station.UVDeriv(r);
            std::fprintf(
                stderr,
                " %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g",
                p.x,
                p.y,
                p.z,
                a.x,
                a.y,
                a.z,
                b.x,
                b.y,
                b.z,
                v.x,
                v.y);
        }
    }
    std::fputc('\n', stderr);
}

/**
 * @brief Records the original ruled net before trimming or any later operation.
 * @param surface Native surface returned by the linear generator.
 */
void CaptureRuled(const SmBSplineSurface& surface) {
    std::fprintf(stderr, "ruled");
    for (auto axis : {SM_SP_U, SM_SP_V}) {
        SmTArray<double> knots;
        SmTArray<ULONG>  mult;
        if (surface.GetKnots(axis, knots, &mult) != SM_SUCCESS ||
            mult.GetSize() != knots.GetSize()) {
            throw std::runtime_error("rail knots");
        }
        std::fprintf(
            stderr,
            " %u %u",
            unsigned(surface.GetDegree(axis)),
            unsigned(surface.GetNumberControlPoints(axis)));
        for (unsigned k = 0; k < knots.GetSize(); ++k) {
            for (unsigned j = 0; j < mult[k]; ++j) {
                std::fprintf(stderr, " %.17g", knots[k]);
            }
        }
    }
    for (unsigned j = 0; j < surface.GetNumberControlPoints(SM_SP_V); ++j) {
        for (unsigned i = 0; i < surface.GetNumberControlPoints(SM_SP_U); ++i) {
            SmPoint3d p;
            double    w;
            if (surface.GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, j, p, w) != SM_SUCCESS) {
                throw std::runtime_error("rail controls");
            }
            std::fprintf(stderr, " %.17g %.17g %.17g %.17g", p.x, p.y, p.z, w);
        }
    }
    std::fputc('\n', stderr);
}
}

#endif

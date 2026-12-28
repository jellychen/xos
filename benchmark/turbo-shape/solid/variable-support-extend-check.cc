/**
 * @file variable-support-extend-check.cc
 * @brief Compares stateful extension of finite planes with the fixed SMLib offset evaluator.
 */

#include "solid/blend/variable-support-extend.h"

#include <StdAfx.h>
#include <nurbs.h>
#include <SmPlane.h>
#include <SmOffsetSurface.h>
#include <SmBSplineSurface.h>
#include <SmAxis2Placement.h>

#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid::Detail;

/**
 * @brief Extracts components of a native point or tangent.
 * @param p Native vector.
 * @return Same coordinates.
 */
glm::dvec3 Coordinates(const auto& p) {
    return {p.x, p.y, p.z};
}

/**
 * @brief Verifies the entire net after each request, including requests that leave it intact.
 * @param chart Local plane with cached poles.
 * @param surface Native offset after processing the same request.
 */
void CheckNet(const PlanarSupport& chart, const SmOffsetSurface& surface) {
    const auto* ext = dynamic_cast<SmBSplineSurface*>(surface.GetExtendedBaseSurface());
    if (!ext || ext->GetNumberControlPoints(SM_SP_U) != 2 ||
        ext->GetNumberControlPoints(SM_SP_V) != 2) {
        throw std::runtime_error("extension topology");
    }
    const auto bounds = ext->GetNaturalUVDomain();
    if (chart.extendedLow_ != glm::dvec2(bounds.GetMin().x, bounds.GetMin().y) ||
        chart.extendedHigh_ != glm::dvec2(bounds.GetMax().x, bounds.GetMax().y)) {
        throw std::runtime_error("extension domain");
    }
    for (unsigned i = 0; i < 4; ++i) {
        SmPoint3d p;
        double    weight;
        if (ext->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i / 2, i % 2, p, weight) !=
                SM_SUCCESS ||
            weight != 1. || Coordinates(p) != chart.poles_[i]) {
            throw std::runtime_error("extension pole");
        }
    }
}

/**
 * @brief Checks joint, alternating and repeated requests from a translated parameter domain.
 * @param context Native allocator.
 * @param seed Stable random sequence per run.
 * @param tilted Select a rotated plane frame.
 */
void Run(SmContext& context, unsigned seed, bool tilted) {
    std::mt19937_64 rng(seed);
    const auto      uniform = [&] { return double(rng() >> 11) * 0x1p-53; };
    for (unsigned i = 0; i < 512; ++i) {
        const SmVector3d x = tilted ? SmVector3d(1., 2., 3.) : SmVector3d(0., 0., -1.);
        const SmVector3d y = tilted ? SmVector3d(2., -1., 0.) : SmVector3d(1., 0., 0.);
        const glm::dvec2 scale{1. + uniform() * 10., 1. + uniform() * 20.};
        const glm::dvec2 lo{-2., -1.}, hi{3., 7.};
        SmPlane          plane(
            {uniform(), uniform(), uniform()},
            x,
            y,
            {scale.x, scale.y},
            SmExtent2d(lo.x, lo.y, hi.x, hi.y),
            &context);
        SmOffsetSurface surface(1., plane);
        surface.SetAllowExtension(TRUE);
        SmAxis2Placement frame;
        plane.GetCanonical(frame);
        PlanarSupport chart{
            Coordinates(frame.GetOriginRef()),
            Coordinates(frame.GetXAxisRef()),
            Coordinates(frame.GetYAxisRef()),
            scale,
            lo,
            hi};
        const double s = uniform() + .125;
        for (const auto q :
             {lo - s,
              hi + s,
              lo,
              hi,
              glm::dvec2(-55., 0.),
              glm::dvec2(0., 88.),
              glm::dvec2(120., -100.),
              glm::dvec2(-55., 0.)}) {
            const double distance = (i % 2 ? -1. : 1.) * (.5 + uniform());
            surface.SetOffsetDistance(distance);
            SmPoint3d  point;
            SmVector3d du, dv;
            if (!ExtendSupport(chart, q) ||
                surface.Evaluate1stDerivatives({q.x, q.y}, TRUE, TRUE, point, du, dv) !=
                    SM_SUCCESS) {
                throw std::runtime_error("extension failure");
            }
            CheckNet(chart, surface);
            const auto local  = chart.Evaluate(q, std::abs(distance), i % 2 ? -1. : 1.);
            auto       normal = du * dv;
            if (!local || normal.Unitize() != SM_SUCCESS || Coordinates(point) != local->point_ ||
                Coordinates(du) != local->du_ || Coordinates(dv) != local->dv_ ||
                Coordinates(normal) * (i % 2 ? -1. : 1.) != local->normal_) {
                throw std::runtime_error("offset jet");
            }
        }
        const auto copy = chart;
        for (double bad :
             {std::numeric_limits<double>::infinity(),
              std::numeric_limits<double>::quiet_NaN(),
              1.e12 + 1.}) {
            if (ExtendSupport(chart, {-1.e5, bad}) || chart.extendedLow_ != copy.extendedLow_ ||
                chart.extendedHigh_ != copy.extendedHigh_ || chart.poles_ != copy.poles_) {
                throw std::runtime_error("invalid request changed the net");
            }
        }
    }
    std::cout << seed << ',' << tilted << ",512,4096,1536\n";
}

}

/**
 * @brief Runs the direct comparison on two independent sets of planes.
 * @return Zero on agreement.
 */
int main() {
    SmContext context;
    std::cout << "seed,tilted,planes,requests,invalid\n";
    for (unsigned seed : {0x5eed037u, 0x5eed038u}) {
        for (bool tilted : {false, true}) {
            Run(context, seed, tilted);
        }
    }
}

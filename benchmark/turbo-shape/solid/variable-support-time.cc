/**
 * @file variable-support-time.cc
 * @brief Checks planar offset jets before timing repeated evaluations on fixed domains.
 */

#include "solid/blend/variable-support.h"

#include <StdAfx.h>
#include <nurbs.h>
#include <SmPlane.h>
#include <SmOffsetSurface.h>
#include <SmBSplineSurface.h>
#include <SmAxis2Placement.h>

#include <chrono>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS::Solid::Detail;

/**
 * @brief Converts a native point or tangent without changing its scale.
 * @param v Native coordinates.
 * @return Three copied components.
 */
glm::dvec3 Coordinates(const auto& v) {
    return {v.x, v.y, v.z};
}

/**
 * @brief Checks all twelve output components on every call before measuring either path.
 * @param context Native allocation context.
 * @param tilted Whether the plane uses a rotated frame.
 * @param outside Whether the batch falls in the extension.
 */
void Run(SmContext& context, bool tilted, bool outside) {
    const SmVector3d x = tilted ? SmVector3d(1., 2., 3.) : SmVector3d(0., 0., -1.);
    const SmVector3d y = tilted ? SmVector3d(2., -1., 0.) : SmVector3d(1., 0., 0.);
    SmPlane          plane({0., 0., 6.}, x, y, {6., 20.}, SmExtent2d(0., 0., 1., 1.), &context);
    SmOffsetSurface  surface(1., plane);
    surface.SetAllowExtension(TRUE);
    SmAxis2Placement frame;
    plane.GetCanonical(frame);
    PlanarSupport chart{
        Coordinates(frame.GetOriginRef()),
        Coordinates(frame.GetXAxisRef()),
        Coordinates(frame.GetYAxisRef()),
        {6., 20.},
        {0.,  0.},
        {1.,  1.}
    };
    const auto native = [&](glm::dvec3 q) {
        surface.SetOffsetDistance(q.z);
        SmPoint3d  point;
        SmVector3d du, dv;
        if (surface.Evaluate1stDerivatives({q.x, q.y}, TRUE, TRUE, point, du, dv) != SM_SUCCESS) {
            throw std::runtime_error("native offset");
        }
        auto normal = du * dv;
        if (normal.Unitize() != SM_SUCCESS) {
            throw std::runtime_error("native normal");
        }
        return VariableSupport{
            Coordinates(point),
            Coordinates(du),
            Coordinates(dv),
            Coordinates(normal) * (q.z < 0. ? -1. : 1.)};
    };
    if (outside) {
        native({-1., .5, 1.});
        const auto* ext = dynamic_cast<SmBSplineSurface*>(surface.GetExtendedBaseSurface());
        if (!ext || ext->GetNumberControlPoints(SM_SP_U) != 2 ||
            ext->GetNumberControlPoints(SM_SP_V) != 2) {
            throw std::runtime_error("bilinear extension");
        }
        const auto bounds   = ext->GetNaturalUVDomain();
        chart.extendedLow_  = {bounds.GetMin().x, bounds.GetMin().y};
        chart.extendedHigh_ = {bounds.GetMax().x, bounds.GetMax().y};
        for (unsigned i = 0; i < 4; ++i) {
            SmPoint3d p;
            double    w;
            if (ext->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i / 2, i % 2, p, w) !=
                    SM_SUCCESS ||
                w != 1.) {
                throw std::runtime_error("native poles");
            }
            chart.poles_[i] = Coordinates(p);
        }
    }
    const auto local = [&](glm::dvec3 q) {
        return chart.Evaluate({q.x, q.y}, std::abs(q.z), q.z < 0. ? -1. : 1.).value();
    };
    std::mt19937_64         rng(0x5eed036);
    const auto              unit = [&] { return double(rng() >> 11) * 0x1p-53; };
    std::vector<glm::dvec3> inputs;
    inputs.reserve(65536);
    for (unsigned i = 0; i < 65536; ++i) {
        const glm::dvec3 q{outside ? -unit() : unit(), unit(), (i % 2 ? -1. : 1.) * (1. + unit())};
        const auto       a = native(q), b = local(q);
        if (a.point_ != b.point_ || a.du_ != b.du_ || a.dv_ != b.dv_ || a.normal_ != b.normal_) {
            throw std::runtime_error("support mismatch");
        }
        inputs.push_back(q);
    }
    const auto measure = [&](auto evaluate, glm::dvec3& sum) {
        const auto start = std::chrono::steady_clock::now();
        for (auto q : inputs) {
            const auto a = evaluate(q);
            sum += a.point_ + a.du_ + a.dv_ + a.normal_;
        }
        return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start)
                   .count() /
               inputs.size();
    };
    for (unsigned round = 0; round < 9; ++round) {
        glm::dvec3 a{}, b{};
        double     reference, kernel;
        if (round % 2) {
            reference = measure(native, a);
            kernel    = measure(local, b);
        } else {
            kernel    = measure(local, b);
            reference = measure(native, a);
        }
        if (a != b) {
            throw std::runtime_error("timing sum");
        }
        std::cout << tilted << ',' << outside << ',' << round << ',' << inputs.size() << ','
                  << reference << ',' << kernel << '\n';
    }
}

}

/**
 * @brief Exercises both support frames on internal and extended domains.
 * @return Zero when all jets match.
 */
int main() {
    SmContext context;
    std::cout << "tilted,outside,round,calls,native_ns,kernel_ns\n";
    for (bool tilted : {false, true}) {
        for (bool outside : {false, true}) {
            Run(context, tilted, outside);
        }
    }
}

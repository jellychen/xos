/**
 * @file variable-law-check.cc
 * @brief Checks mapped, reversed and repeatedly extended laws against unmodified SMLib.
 */

#include "solid/blend/variable-law.h"

#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
#include <SmFilletExecutive.h>

#include <iostream>
#include <random>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief Aggregates differences for one degree, profile family and direction.
 */
struct Results {
    unsigned calls_{}, rejected_{}, status_{}, radius_{}, slope_{}, second_{}, knots_{}, poles_{},
        signs_{};

    /**
     * @brief Counts signed zeros separately and never accepts nonfinite data.
     * @param a Local value.
     * @param b Reference value.
     * @return Whether the numeric comparison failed.
     */
    bool Different(double a, double b) {
        signs_ += a == 0. && b == 0. && std::signbit(a) != std::signbit(b);
        return !std::isfinite(a) || !std::isfinite(b) || a != b;
    }

    /**
     * @brief Checks the full active profile after each trial, including rejections.
     * @param local Current kernel spline.
     * @param native Active SMLib law curve.
     */
    void Compare(const Curve& local, SmBSplineCurve& native) {
        const auto n = native.GetNumberControlPoints();
        const auto p = native.GetDegree();
        if (local.Controls().size() != n || local.Space().Degree() != p) {
            ++knots_;
            return;
        }
        std::vector<double> knots(n + p + 1);
        if (native.GetKnotsExpert(0, n + p, knots.data()) != SM_SUCCESS) {
            throw std::runtime_error("knots");
        }
        for (unsigned i = 0; i < knots.size(); ++i) {
            knots_ += Different(knots[i], local.Space().Knots()[i]);
        }
        for (unsigned i = 0; i < n; ++i) {
            SmPoint3d point;
            double    weight;
            if (native.GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, point, weight) !=
                SM_SUCCESS) {
                throw std::runtime_error("controls");
            }
            poles_ += Different(point.x, local.Controls()[i].x);
            poles_ += Different(point.y, local.Controls()[i].y);
            poles_ += Different(point.z, local.Controls()[i].z);
            poles_ += Different(weight, local.Controls()[i].w);
        }
    }
};

/**
 * @brief Alternates extrapolation directions and revisits the original knots.
 * @param context Native allocator.
 * @param degree Profile degree.
 * @param group Profile family and edge mapping.
 * @param reverse Orientation relative to the edge.
 * @param rng Shared deterministic random stream.
 * @param totals Accumulated checks.
 */
void Check(
    SmContext&       context,
    unsigned         degree,
    unsigned         group,
    bool             reverse,
    std::mt19937_64& rng,
    Results&         totals) {
    std::vector<double> knots(degree + 1, 0.);
    if (group) {
        knots.insert(knots.end(), group == 2 ? degree : 1, .25);
        knots.push_back(.5);
        knots.insert(knots.end(), group == 2 ? degree : 1, .75);
    }
    knots.insert(knots.end(), degree + 1, 1.);
    const auto              n = knots.size() - degree - 1;
    std::vector<gw_CPOINT>  controls(n);
    std::vector<glm::dvec4> points(n);
    for (unsigned i = 0; i < n; ++i) {
        const double value = 1. + double(rng() >> 11) * 0x1p-52;
        controls[i]        = {value, 0., 0., 1.};
        points[i]          = {value, 0., 0., 1.};
    }
    if (group == 3) {
        controls.back().x = points.back().x = controls.front().x;
    }
    if (group == 5) {
        for (unsigned i = 0; i < n; ++i) {
            controls[i].x = points[i].x = 2.;
        }
    }
    if (group == 6) {
        knots[degree + 1] = .182763;
        knots[n - 1]      = .886213;
    }
    const glm::dvec2   map = group == 7   ? glm::dvec2(.5, .5 + 1.e-14)
                             : group == 4 ? glm::dvec2(.125, .875)
                                          : glm::dvec2(0., 1.);
    SmBSplineFilletLaw native(
        new (context) SmBSplineCurve(
            3, n - 1, knots.size() - 1, degree, controls.data(), knots.data(), &context),
        SmExtent1d(map.x, map.y));
    Detail::VariableLaw law(Curve::Create(Basis::Create(degree, knots).value(), points).value());
    for (double t :
         {0., 1., .25, .5, .75, -1.e-13, 1. + 1.e-13, -.01, 1.2, -.75, .5, 3., -4., .25}) {
        double     expected[3]{};
        const auto parameter = 8. * t - 2.;
        const bool ok =
            native.Evaluate(parameter, SmExtent1d(-2., 6.), reverse, expected) == SM_SUCCESS;
        const auto value = law.Evaluate(parameter, {-2., 6.}, map, reverse);
        ++totals.calls_;
        totals.rejected_ += !ok;
        totals.status_ += value.has_value() != ok;
        auto* active = native.GetExtendedCurve();
        totals.Compare(law.Profile(), active ? *active : *native.GetLawCurve());
        if (!ok || !value) {
            continue;
        }
        totals.radius_ += totals.Different(value->x, expected[0]);
        totals.slope_ += totals.Different(value->y, expected[1]);
        totals.second_ += totals.Different(value->z, expected[2]);
    }
}

}

/**
 * @brief Prints per-family counts and fails on any numerical or status discrepancy.
 */
int main() {
    SmContext       context;
    std::mt19937_64 rng(0x5eed034);
    bool            failed = false;
    std::cout << "degree,group,reversed,calls,rejected,status_errors,radius_errors,slope_errors,"
                 "second_errors,knot_errors,pole_errors,zero_signs\n";
    for (unsigned p = 1; p <= 3; ++p) {
        for (unsigned group = 0; group < 8; ++group) {
            for (bool reverse : {false, true}) {
                Results r;
                for (int i = 0; i < 256; ++i) {
                    Check(context, p, group, reverse, rng, r);
                }
                std::cout << p << ',' << group << ',' << reverse << ',' << r.calls_ << ','
                          << r.rejected_ << ',' << r.status_ << ',' << r.radius_ << ',' << r.slope_
                          << ',' << r.second_ << ',' << r.knots_ << ',' << r.poles_ << ','
                          << r.signs_ << '\n';
                failed |= r.status_ || r.radius_ || r.slope_ || r.second_ || r.knots_ || r.poles_;
            }
        }
    }
    return failed;
}

/**
 * @file variable-law-time.cc
 * @brief Times bounded mapped radius calls after comparing every jet with SMLib.
 */

#include "solid/blend/radius-spline.h"
#include "solid/blend/variable-law.h"

#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
#include <SmFilletExecutive.h>

#include <chrono>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief Times one complete batch and retains the sum of all three components.
 * @param parameters Edge coordinates in traversal order.
 * @param evaluate One of the previously checked evaluators.
 * @param expected Reference sum.
 * @return Mean nanoseconds per call.
 */
double Measure(std::span<const double> parameters, auto evaluate, glm::dvec3 expected) {
    glm::dvec3 sum(0.);
    const auto start = std::chrono::steady_clock::now();
    for (double t : parameters) {
        sum += evaluate(t);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    if (sum != expected) {
        throw std::runtime_error("changed radius sum");
    }
    return std::chrono::duration<double, std::nano>(elapsed).count() / parameters.size();
}

/**
 * @brief Compares all evaluators in alternating order on a single degree.
 * @param context Native allocator.
 * @param degree Polynomial degree.
 * @param parameters Shared input stream with endpoints and knot hits.
 */
void Run(SmContext& context, unsigned degree, std::span<const double> parameters) {
    std::vector<double> knots(degree + 1, 0.);
    knots.insert(knots.end(), {.25, .5, .75});
    knots.insert(knots.end(), degree + 1, 1.);
    std::vector<double> radii{1.3, 1.6, 2.1, 1.7, 2.2, 1.9, 1.2};
    radii.resize(degree + 4);
    std::vector<gw_CPOINT> controls;
    for (const auto radius : radii) {
        controls.push_back({radius, 0., 0., 1.});
    }
    const auto          law = RadiusSpline::Create(degree, knots, radii).value();
    Detail::VariableLaw mutableLaw(law.Profile());
    SmBSplineFilletLaw  reference(
        new (context) SmBSplineCurve(
            3,
            controls.size() - 1,
            knots.size() - 1,
            degree,
            controls.data(),
            knots.data(),
            &context),
        SmExtent1d(0., 1.));
    const SmExtent1d interval(-2., 6.);
    const auto       native = [&](double t) {
        double data[3];
        if (reference.Evaluate(t, interval, TRUE, data) != SM_SUCCESS) {
            throw std::runtime_error("native law");
        }
        return glm::dvec3(data[0], data[1], data[2]);
    };
    const auto bounded = [&](double t) { return law.Jet(t, {-2., 6.}, {0., 1.}, true).value(); };
    const auto solver  = [&](double t) {
        return mutableLaw.Evaluate(t, {-2., 6.}, {0., 1.}, true).value();
    };
    glm::dvec3 sum(0.);
    for (double t : parameters) {
        const auto expected = native(t);
        if (bounded(t) != expected || solver(t) != expected) {
            throw std::runtime_error("different mapped jet");
        }
        sum += expected;
    }
    for (unsigned i = 0; i < 9; ++i) {
        std::array<double, 3> ns;
        for (unsigned j = 0; j < 3; ++j) {
            const auto index = (i + j) % 3;
            ns[index]        = index == 0   ? Measure(parameters, native, sum)
                               : index == 1 ? Measure(parameters, bounded, sum)
                                            : Measure(parameters, solver, sum);
        }
        std::cout << degree << ',' << i << ',' << parameters.size() << ',' << ns[0] << ',' << ns[1]
                  << ',' << ns[2] << '\n';
    }
}

}

/**
 * @brief Runs the validated degree-one through cubic timing batches.
 * @return Zero on exact agreement.
 */
int main() {
    SmContext           context;
    std::mt19937_64     rng(0x5eed035);
    std::vector<double> parameters{-2., 0., 2., 4., 6.};
    while (parameters.size() < 131072) {
        parameters.push_back(double(rng() >> 11) * 0x1p-50 - 2.);
    }
    std::cout << "degree,round,calls,native_ns,bounded_ns,solver_ns\n";
    for (unsigned degree = 1; degree <= 3; ++degree) {
        Run(context, degree, parameters);
    }
}

/**
 * @file variable-extension.cc
 * @brief Direct G1 comparisons on oblique linear splines, followed by alternating timed runs.
 */

#include "solid/blend/variable-extend.h"

#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>

#include <array>
#include <chrono>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief One shared input with independently owned curve representations.
 */
struct Case {
    Curve                           local_;
    std::unique_ptr<SmBSplineCurve> native_;
    double                          target_;

    /**
     * @brief Extends in the native allocator with no extra interval padding.
     * @return Original output owned by the caller.
     */
    std::unique_ptr<SmBSplineCurve> Native() const {
        SmBSplineCurve* result = nullptr;
        if (native_->CreateExtendedCurve(*native_->GetContext(), target_, SM_CT_G1, result, TRUE) !=
                SM_SUCCESS ||
            !result) {
            throw std::runtime_error("native extension failed");
        }
        return std::unique_ptr<SmBSplineCurve>(result);
    }
};

/**
 * @brief Makes a nonuniform open polyline with random segment directions.
 * @param context Native allocator.
 * @param rng Repeatable input stream.
 * @param index Selects endpoint, polygon size and extension distance.
 * @return Shared case.
 */
Case Generate(SmContext& context, std::mt19937_64& rng, unsigned index) {
    const auto              sample = [&] { return static_cast<double>(rng() >> 11) * 0x1p-53; };
    const auto              size   = 2 + rng() % 15;
    std::vector<glm::dvec4> poles(size);
    std::vector<gw_CPOINT>  controls(size);
    std::vector<double>     knots(size + 2);
    knots[0] = knots[1] = -sample() * 8.;
    for (unsigned i = 0; i < size; ++i) {
        auto& p  = controls[i];
        p.x      = 50. * sample() - 25.;
        p.y      = 50. * sample() - 25.;
        p.z      = 50. * sample() - 25.;
        p.w      = NL_NOW;
        poles[i] = {p.x, p.y, p.z, 1.};
        if (i) {
            knots[i + 1] = knots[i] + .01 + 3. * sample();
        }
    }
    knots.back()                = knots[size];
    const double         length = knots.back() - knots.front();
    constexpr std::array factors{.001, .1, .9, 1., 3., 20., 512., 10000.};
    const double         offset = length * factors[(index / 2) % factors.size()];
    const double         target = index % 2 ? knots.front() - offset : knots.back() + offset;
    auto                 curve  = Curve::Create(Basis::Create(1, knots).value(), poles).value();
    auto*                native = new (context)
        SmBSplineCurve(3, size - 1, size + 1, 1, controls.data(), knots.data(), &context);
    return {std::move(curve), std::unique_ptr<SmBSplineCurve>(native), target};
}

/**
 * @brief Checks every control and knot before permitting the timing pass.
 * @param input Shared case.
 * @return Number of output controls.
 */
std::size_t Check(const Case& input) {
    const auto          reference = input.Native();
    const auto          local = Detail::ExtendVariableSpine(input.local_, input.target_).value();
    const auto          n     = reference->GetNumberControlPoints();
    std::vector<double> knots(n + 2);
    if (reference->IsRational() || reference->GetDegree() != 1 || n != local.Controls().size() ||
        reference->GetKnotsExpert(0, n + 1, knots.data()) != SM_SUCCESS ||
        !std::ranges::equal(knots, local.Space().Knots())) {
        throw std::runtime_error("different spline space");
    }
    for (unsigned i = 0; i < n; ++i) {
        SmPoint3d p;
        double    weight;
        if (reference->GetControlPoint(SM_CP_NON_RATIONAL, i, p, weight) != SM_SUCCESS ||
            local.Controls()[i] != glm::dvec4(p.x, p.y, p.z, weight)) {
            throw std::runtime_error("different control");
        }
    }
    return n;
}

/**
 * @brief Times construction, control count access and destruction.
 * @param cases Prevalidated batch.
 * @param expected Total output size for the batch.
 * @param run One extension returning its control count.
 * @return Nanoseconds per requested extension.
 */
double Measure(const std::vector<Case>& cases, std::size_t expected, auto run) {
    std::size_t total = 0;
    const auto  begin = std::chrono::steady_clock::now();
    for (const auto& input : cases) {
        total += run(input);
    }
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    if (total != expected) {
        throw std::runtime_error("changed output size");
    }
    return std::chrono::duration<double, std::nano>(elapsed).count() / cases.size();
}

}

/**
 * @brief Runs exact geometry checks and reports each repetition for median calculation.
 * @return Zero after successful comparisons.
 */
int main() {
    SmContext         context;
    std::mt19937_64   rng(0x5eed033);
    std::vector<Case> cases;
    std::size_t       count = 0;
    for (unsigned i = 0; i < 16384; ++i) {
        cases.push_back(Generate(context, rng, i));
        count += Check(cases.back());
    }
    const auto native = [](const Case& input) { return input.Native()->GetNumberControlPoints(); };
    const auto local  = [](const Case& input) {
        return Detail::ExtendVariableSpine(input.local_, input.target_).value().Controls().size();
    };
    std::cout << "round,cases,controls,native_ns,local_ns\n";
    for (unsigned i = 0; i < 11; ++i) {
        const auto a = i % 2 ? Measure(cases, count, native) : Measure(cases, count, local);
        const auto b = i % 2 ? Measure(cases, count, local) : Measure(cases, count, native);
        std::cout << i << ',' << cases.size() << ',' << count << ',' << (i % 2 ? a : b) << ','
                  << (i % 2 ? b : a) << '\n';
    }
}

/**
 * @file variable-march-time.cc
 * @brief Times split planar traces on oriented radius laws with a fixed local frame.
 */

#include "variable-input.h"
#include "solid/blend/radius-spline.h"
#include "solid/blend/variable-trace.h"

#include <chrono>
#include <iostream>
#include <span>
#include <utility>
#include <vector>

namespace {

using XOS::TS::Solid::RadiusSpline;

/**
 * @brief Traces both edges from the local origin, including station refinement.
 * @param laws Oriented profiles from the split sweep generator.
 * @return Combined number of stations across all traces.
 */
std::size_t Run(std::span<const RadiusSpline> laws) {
    using XOS::TS::Solid::Detail::VariableTrace;
    const glm::dmat3 frame{
        {0., 0., 1.},
        {1., 1., 0.},
        {0., 0., 0.}
    };
    std::size_t count = 0;
    for (const auto& law : laws) {
        count += VariableTrace(law.Profile(), 6., 2., 20., true, glm::dvec2(0., .3), frame).size();
        count += VariableTrace(law.Profile(), 14., 2., 20., true, glm::dvec2(.3, 1.), frame).size();
    }
    return count;
}

}

/**
 * @brief Warms the evaluator and times four batches with the same inputs.
 * @return Nonzero on invalid input or a changed station count.
 */
int main() {
    std::vector<RadiusSpline> laws;
    VariableTests::Input      row;
    while (row.Read()) {
        if (row.kind_ != 'C' || row.id_ != laws.size()) {
            return 1;
        }
        auto law = RadiusSpline::Create(row.degree_, row.knots_, row.radii_);
        if (!law) {
            return 1;
        }
        if (row.reverse_) {
            law = law->Reversed();
            if (!law) {
                return 1;
            }
        }
        laws.push_back(std::move(*law));
    }
    if (!std::cin.eof() || laws.size() != 1024) {
        return 1;
    }
    const auto expected = Run(laws);
    using Clock         = std::chrono::steady_clock;
    const auto start    = Clock::now();
    for (unsigned i = 0; i < 4; ++i) {
        if (Run(laws) != expected) {
            return 1;
        }
    }
    const std::chrono::duration<double, std::milli> elapsed = Clock::now() - start;
    std::cout << laws.size() << ' ' << expected << ' ' << elapsed.count() / 4. << '\n';
}

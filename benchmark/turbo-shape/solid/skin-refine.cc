/**
 * @file skin-refine.cc
 * @brief Compares the shared skin row pass directly against SMLib on clamped curves.
 */

#include "solid/construct/skin.h"
#include "solid/curve/curve.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>
#include <glm/geometric.hpp>
#include <StdAfx.h>
#include <nurbs.h>

namespace {
using namespace XOS::TS::Solid;
using Values = std::vector<double>;
using Poles  = std::vector<glm::dvec4>;

/**
 * @brief Calls the original refinement with a separate control buffer and storage lifetime.
 * @param knots Full source vector, including clamp knots.
 * @param add Sorted insertions, possibly at existing interior coordinates.
 * @param controls Immutable homogeneous row.
 * @param degree Source and target degree.
 * @param rational Whether the original row uses explicit weights.
 * @return Every original output control in homogeneous form.
 * @throws std::runtime_error If the native routine rejects a fixture.
 */
Poles Reference(Values& knots, Values& add, const Poles& controls, unsigned degree, bool rational) {
    std::vector<NL_CPOINT> in, out(controls.size() + add.size());
    in.reserve(controls.size());
    for (const auto& p : controls) {
        in.push_back({p.x, p.y, p.z, rational ? p.w : NL_NOW});
    }
    NL_STACKS memory{};
    NL_CURVE  curve{};
    N_InitNurbs(&memory);
    const bool failed =
        N_CrvFromCPtsAndKnots(
            &curve, in.data(), in.size() - 1, degree, knots.data(), knots.size() - 1, &memory) ||
        N_CrvRefineToKnotVector(&curve, add.data(), add.size() - 1, out.data());
    N_EndNurbs(&memory);
    if (failed) {
        throw std::runtime_error("native refinement refused");
    }
    Poles result;
    result.reserve(out.size());
    for (const auto& p : out) {
        result.emplace_back(p.x, p.y, p.z, p.w == NL_NOW ? 1. : p.w);
    }
    return result;
}

/**
 * @brief Compares one degree and weight family, then checks geometric displacement.
 * @param degree Degree shared by each source and target curve.
 * @param rational Generate nonconstant positive weights.
 * @return Whether all controls agreed and the original shape was preserved at sampled points.
 */
bool Check(unsigned degree, bool rational) {
    std::mt19937_64    rng(0x423105 + 2 * degree + rational);
    std::size_t        fields = 0, differences = 0, existing = 0;
    double             peak   = 0.;
    constexpr unsigned kCount = 10000;
    for (unsigned row = 0; row < kCount; ++row) {
        Values knots(degree + 1, -1.), add;
        bool   shared = false;
        for (unsigned j = 1; j < 10; ++j) {
            const auto t      = (double(j) + double(rng() % 1024) / 4096.) * .2 - 1.;
            const auto copies = 1 + rng() % degree;
            const auto kept   = j == 1 ? 0 : rng() % (copies + 1);
            knots.insert(knots.end(), kept, t);
            add.insert(add.end(), copies - kept, t);
            shared |= kept > 0 && kept < copies;
        }
        existing += shared;
        knots.insert(knots.end(), degree + 1, 1.);
        Poles      poles(knots.size() - degree - 1);
        const auto unit = [&]() { return double(rng() >> 11) * 0x1p-53; };
        for (std::size_t i = 0; i < poles.size(); ++i) {
            const auto weight = rational ? .5 + (i % 2) + .25 * unit() : 1.;
            poles[i]          = glm::dvec4{unit() - .5, unit() - .5, unit() - .5, 1.} * weight;
        }
        Values merged;
        std::ranges::merge(knots, add, std::back_inserter(merged));
        const auto basis = Basis::Adopt(degree, std::move(merged)).value();
        Poles      out(basis.Count());
        if (!Detail::RefineSkinRow(poles, knots, add, basis, out)) {
            throw std::runtime_error("local refinement refused");
        }
        const auto expected = Reference(knots, add, poles, degree, rational);
        for (std::size_t i = 0; i < out.size(); ++i) {
            for (unsigned j = 0; j < 4; ++j) {
                ++fields;
                differences += std::bit_cast<std::uint64_t>(out[i][j]) !=
                               std::bit_cast<std::uint64_t>(expected[i][j]);
            }
        }
        const auto before = Curve::Create(Basis::Create(degree, knots).value(), poles).value();
        const auto after  = Curve::Create(basis, out).value();
        for (unsigned i = 0; i <= 16; ++i) {
            const double t     = i * .125 - 1.;
            const auto   delta = glm::distance(before.Point(t).value(), after.Point(t).value());
            if (!std::isfinite(delta)) {
                throw std::runtime_error("nonfinite refinement");
            }
            peak = std::max(peak, delta);
        }
    }
    std::cout << degree << ',' << rational << ',' << kCount << ',' << existing << ',' << fields
              << ',' << differences << ',' << 17 * kCount << ',' << peak << '\n';
    return differences == 0 && peak <= 1.e-12;
}

}

/**
 * @brief Exercises polynomial and positive rational rows with degrees one through five.
 * @return Nonzero for any mismatch, lost shape or invalid fixture.
 */
int main() {
    std::cout << std::setprecision(17)
              << "degree,rational,calls,existing,fields,different,points,peak\n";
    bool ok = true;
    for (unsigned degree = 1; degree <= 5; ++degree) {
        for (bool rational : {false, true}) {
            ok &= Check(degree, rational);
        }
    }
    return ok ? 0 : 1;
}

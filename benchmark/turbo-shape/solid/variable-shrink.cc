/**
 * @file variable-shrink.cc
 * @brief Compares physical fillet chart extraction with the pinned SMLib surface.
 */

#include "solid/blend/variable-chart.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>
#include <SmNurbsCrv.h>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief Compares each expanded knot and isolates unsafe native results.
 * @return Nonzero if an invalid direction was accepted or a valid result differs.
 */
int CheckSpacing() {
    std::mt19937_64 random(0x5eed034);
    const auto      transverse = Basis::Uniform(1).value();
    unsigned        failed     = 0;
    std::cout << "group,count,invalid,unchanged,fields,different\n";
    for (unsigned group = 0; group < 10; ++group) {
        unsigned invalid = 0, unchanged = 0, fields = 0, different = 0;
        for (unsigned sample = 0; sample < 10000; ++sample) {
            const double          x = double(random() >> 11) * 0x1p-53;
            const double          a = .2 + .5 * x;
            const double          d = (double(random() >> 11) * 0x1p-53 + .001) * 1.e-8;
            std::array<double, 4> inside{};
            switch (group) {
            case 0:  inside = {a, a + d, .8, .9}; break;
            case 1:  inside = {a, a, a + d, a + d}; break;
            case 2:  inside = {a, a + d * 1.e-4, .8, .9}; break;
            case 3:  inside = {d, .3, .5, .7}; break;
            case 4:  inside = {.1, .3, .5, 1. - d}; break;
            case 5:  inside = {.1, .3, 1. - 2. * d, 1. - d}; break;
            case 6:  inside = {a, a + d, a + 2. * d, a + 3. * d}; break;
            case 7:  inside = {a, a, a, a + d * 1.e-4}; break;
            case 8:  inside = {a, a + 1.2e-8, .8, .9}; break;
            default: inside = {a, .75, .8, .9}; break;
            }
            std::vector<double> knots{0., 0., 0., 0.};
            knots.insert(knots.end(), inside.begin(), inside.end());
            knots.insert(knots.end(), 4, 1.);
            auto                    basis = Basis::Adopt(3, std::vector<double>(knots)).value();
            std::vector<glm::dvec4> controls;
            for (unsigned j = 0; j < 2; ++j) {
                for (unsigned i = 0; i < 8; ++i) {
                    controls.emplace_back(i, j, x, 1.);
                }
            }
            const auto original = Surface::Nurbs(basis, transverse, controls);
            if (!original) {
                throw std::runtime_error("test input unavailable");
            }
            gw_KNOTVECTOR native{11, knots.data()};
            sm_FixupKnotVector(&native, SM_EFF_ZERO_PARAM);
            const auto current = Detail::VariableChart::Conditioned(original);
            if (!std::ranges::is_sorted(knots)) {
                ++invalid;
                different += bool(current);
                continue;
            }
            if (!current) {
                ++different;
                continue;
            }
            unchanged += current.ControlNet() == original.ControlNet();
            const auto actual = current.ControlNet()->basis_[0].Knots();
            if (actual.size() != knots.size()) {
                throw std::runtime_error("changed knot count");
            }
            for (std::size_t i = 0; i < knots.size(); ++i) {
                ++fields;
                different += std::bit_cast<std::uint64_t>(actual[i]) !=
                             std::bit_cast<std::uint64_t>(knots[i]);
            }
        }
        std::cout << group << ",10000," << invalid << ',' << unchanged << ',' << fields << ','
                  << different << '\n';
        failed += different;
    }
    return failed ? 1 : 0;
}

/**
 * @brief Ensures the spread cannot publish a reversed end span or mutate its input.
 */
void CheckInvalid() {
    const auto u = Basis::Adopt(3, {0., 0., 0., 0., 1. - 2.e-9, 1. - 1.e-9, 1., 1., 1., 1.});
    const auto v = Basis::Uniform(1);
    std::vector<glm::dvec4> controls;
    for (unsigned j = 0; j < 2; ++j) {
        for (unsigned i = 0; i < 6; ++i) {
            controls.emplace_back(i, j, 0., 1.);
        }
    }
    const auto original = Surface::Nurbs(u.value(), v.value(), controls);
    if (!original || Detail::VariableChart::Conditioned(original) ||
        original.ControlNet()->basis_[0].Knots()[4] != 1. - 2.e-9 ||
        Detail::VariableChart::Conditioned(Surface{})) {
        throw std::runtime_error("invalid spacing accepted");
    }
}

/**
 * @brief Compares one surface, including repeated knots and all homogeneous controls.
 * @param context Native object owner.
 * @param index Deterministic case number.
 * @param random Generator for knot distances and positive weights.
 * @return True for an exact match.
 */
bool Compare(SmContext& context, unsigned index, std::mt19937_64& random) {
    const auto                unit = [&] { return double(random() >> 11) * 0x1p-53; };
    const double              base = 2. + unit();
    const double              gap  = std::array{2.e-9, 9.e-9, 1.e-8, 1.1e-8, 1.e-5, .01}[index % 6];
    const double              near = base + gap;
    std::vector<double>       u{0., 0., 0., 0., 1., base, near, 4., 5., 5., 5., 5.};
    std::vector<double>       v{0., 0., 0., 1., 1., 1.};
    std::array<gw_CPOINT, 24> points{};
    std::array<gw_CPOINT*, 8> rows{};
    std::vector<glm::dvec4>   controls(points.size());
    for (unsigned i = 0; i < 8; ++i) {
        rows[i] = points.data() + i * 3;
        for (unsigned j = 0; j < 3; ++j) {
            const double w = (index % 2) != (index >= 2400) ? 1. : .75 + unit();
            const double x = i * w, y = j * w, z = unit() * w;
            auto&        p      = rows[i][j];
            p.x                 = x;
            p.y                 = y;
            p.z                 = z;
            p.w                 = w;
            controls[j * 8 + i] = {x, y, z, w};
        }
    }
    auto native = std::unique_ptr<SmBSplineSurface>(
        new (context) SmBSplineSurface(7, 2, 3, 2, 11, 5, rows.data(), u.data(), v.data()));
    Detail::VariableChart chart;
    chart.support_      = Surface::Nurbs({
        {Basis::Adopt(3, std::move(u)).value(), Basis::Adopt(2, std::move(v)).value()},
        std::move(controls)
    });
    const auto original = chart.support_;
    chart.support_      = Detail::VariableChart::Conditioned(original);
    if (!chart.support_ || original.ControlNet()->basis_[0].Knots()[6] != near) {
        throw std::runtime_error("invalid or mutated input");
    }

    /*
     * Check the independently constructed physical support before either
     * side can discard a short span during patch extraction.
     */
    ULONG   nu, nv;
    double *uKnots, *vKnots;
    if (native->GetKnotsPointers(nu, nv, uKnots, vKnots) != SM_SUCCESS) {
        throw std::runtime_error("missing input basis");
    }
    const auto& axes = chart.support_.ControlNet()->basis_;
    if (nu != axes[0].Knots().size() || nv != axes[1].Knots().size() ||
        !std::equal(axes[0].Knots().begin(), axes[0].Knots().end(), uKnots) ||
        !std::equal(axes[1].Knots().begin(), axes[1].Knots().end(), vKnots)) {
        throw std::runtime_error("input basis mismatch");
    }

    const auto mode = index / 6 % 4;
    chart.range_    = mode == 0   ? glm::dvec2(.5, near)
                      : mode == 1 ? glm::dvec2(near, 4.5)
                      : mode == 2 ? glm::dvec2(.5, base)
                                  : glm::dvec2(.5, 4.5);
    SmExtent2d range(chart.range_.x, 0., chart.range_.y, 1.);
    if (native->TrimWithDomain(range) != SM_SUCCESS || !chart.Shrink()) {
        throw std::runtime_error("trim refused");
    }
    const auto& net = *chart.support_.ControlNet();
    ULONG       n, m;
    double *    a, *b;
    if (native->GetKnotsPointers(n, m, a, b) != SM_SUCCESS) {
        throw std::runtime_error("knots unavailable");
    }
    const auto ku = net.basis_[0].Knots(), kv = net.basis_[1].Knots();
    const auto same = [](double x, double y) {
        return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);
    };
    const auto width  = net.basis_[0].Count();
    const auto height = net.basis_[1].Count();
    const bool shape  = n == ku.size() && m == kv.size() &&
                       native->GetNumberControlPoints(SM_SP_U) == width &&
                       native->GetNumberControlPoints(SM_SP_V) == height;
    unsigned   fields = 0, different = 0;
    const auto check = [&](double x, double y) {
        ++fields;
        different += !same(x, y);
    };
    if (shape) {
        for (unsigned i = 0; i < n; ++i) {
            check(a[i], ku[i]);
        }
        for (unsigned j = 0; j < m; ++j) {
            check(b[j], kv[j]);
        }
        for (unsigned j = 0; j < height; ++j) {
            for (unsigned i = 0; i < width; ++i) {
                SmPoint3d p;
                double    w;
                if (native->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, j, p, w) != SM_SUCCESS) {
                    throw std::runtime_error("pole unavailable");
                }
                const auto& q = net.controls_[j * width + i];
                check(p.x, q.x);
                check(p.y, q.y);
                check(p.z, q.z);
                check(w, q.w);
            }
        }
    }
    std::cout << index << ',' << mode << ',' << index % 6 << ',' << shape << ',' << fields << ','
              << different << '\n';
    return shape && !different;
}

}

/**
 * @brief Exercises both ends of a short span around the native snapping threshold.
 * @param argc Argument count.
 * @param argv Optional --knots selects the direct spacing stress test.
 * @return Nonzero for any missing or different field.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--knots") {
        return CheckSpacing();
    }
    if (argc != 1) {
        return 2;
    }
    CheckInvalid();
    SmContext       context;
    std::mt19937_64 random(0x5eed033);
    std::cout << "id,mode,spacing,shape,fields,different\n";
    unsigned failed = 0;
    for (unsigned i = 0; i < 4800; ++i) {
        failed += !Compare(context, i, random);
    }
    return failed ? 1 : 0;
}

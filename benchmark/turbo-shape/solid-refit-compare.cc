/**
 * @file solid-refit-compare.cc
 * @brief Replays the separable surface fit with isolated native point and approximation calls.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>
#else
#include <solid/net/refit.h>
#include <solid/surface/surface.h>
#include <glm/geometric.hpp>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Places equally spaced knots with clamped ends.
 * @param count Control count.
 * @param p Degree.
 * @param a First parameter.
 * @param b Last parameter.
 * @return Native interval knot vector.
 */
std::vector<double> Space(unsigned count, unsigned p, double a, double b) {
    std::vector<double> knots(count + p + 1, b);
    std::fill_n(knots.begin(), p + 1, a);
    for (unsigned i = 1; i < count - p; ++i) {
        knots[p + i] = a + (b - a) * (double(i) / double(count - p));
    }
    return knots;
}

/**
 * @brief Executes a native least-squares fit and releases the scratch stack.
 * @param points Spatial samples.
 * @param parameters Sample parameters.
 * @param knots Target knot vector.
 * @param count Requested pole count.
 * @param degree Requested degree.
 * @param out Output row.
 * @param stride Stride between consecutive controls.
 * @return True if the reference returned a curve.
 */
bool Fit(
    std::vector<NL_POINT>& points,
    std::vector<double>&   parameters,
    std::vector<double>&   knots,
    unsigned               count,
    unsigned               degree,
    NL_POINT*              out,
    unsigned               stride) {
    NL_STACKS memory{};
    N_InitNurbs(&memory);
    NL_CURVE curve{};
    N_CrvInitArrays(&curve);
    NL_KNOTVECTOR basis{NL_INDEX(knots.size() - 1), knots.data()};
    const auto    status = N_FitCrvApproxKnots(
        points.data(),
        NL_INDEX(points.size() - 1),
        NL_EPOINT,
        parameters.data() + 1,
        &basis,
        count - 1,
        NL_DEGREE(degree),
        &curve,
        &memory);
    if (!status) {
        for (unsigned i = 0; i < count; ++i) {
            const auto& h   = curve.pol->Pw[i];
            out[i * stride] = {h.x, h.y, h.z};
        }
    }
    N_EndNurbs(&memory);
    return !status;
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Checks the bound on the source and fitted surfaces at independent stations.
 * @param input Original polynomial net.
 * @param fit Result after the two fits.
 * @param bound Certified maximum gap.
 * @return True when all stations are covered.
 */
bool Check(const Tensor& input, const Tensor& fit, double bound) {
    const auto a = Surface::Nurbs(input.basis_[0], input.basis_[1], input.controls_);
    const auto b = Surface::Nurbs(fit.basis_[0], fit.basis_[1], fit.controls_);
    const auto u = input.basis_[0].Range(), v = input.basis_[1].Range();
    for (int i = 0; i <= 12; ++i) {
        for (int j = 0; j <= 12; ++j) {
            const auto x = std::lerp(u.x, u.y, i / 12.), y = std::lerp(v.x, v.y, j / 12.);
            const auto p = a.Point(x, y), q = b.Point(x, y);
            if (!p || !q || !(glm::distance(*p, *q) <= bound + 2.e-13 * (1. + glm::length(*p)))) {
                return false;
            }
        }
    }
    return true;
}
#endif
}

/**
 * @brief Replays polynomial net rows and prints every knot and Cartesian control.
 * @param argc Number of command arguments.
 * @param argv Optional timing mode.
 * @return Zero on complete replay.
 */
int main(int argc, char** argv) {
    const bool timing = argc == 2 && std::string_view(argv[1]) == "--time";
    std::cout << std::setprecision(17);
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#endif
    unsigned nu, nv, p, q, du, dv, su, sv;
    while (std::cin >> nu >> nv >> p >> q >> du >> dv >> su >> sv) {
        if (!du || !dv || du > 16 || dv > 16 || !su || !sv || su > 4096 - du || sv > 4096 - dv ||
            !p || !q || p > 16 || q > 16 || nu <= p || nv <= q || nu > 65536 / nv ||
            (4 * (du + su) + 1) * (4 * (dv + sv) + 1) > (1u << 20)) {
            return 1;
        }
        std::vector<double> u(nu + p + 1), v(nv + q + 1);
        for (auto& t : u) {
            std::cin >> t;
        }
        for (auto& t : v) {
            std::cin >> t;
        }
#ifdef TS_REFERENCE_SMLIB
        std::vector<NL_CPOINT>  net(nu * nv);
        std::vector<NL_CPOINT*> rows(nu);
        for (unsigned i = 0; i < nu; ++i) {
            rows[i] = net.data() + i * nv;
            for (unsigned j = 0; j < nv; ++j) {
                auto& h = rows[i][j];
                std::cin >> h.x >> h.y >> h.z;
                h.w = NL_NOW;
            }
        }
        if (!std::cin) {
            return 2;
        }
        const std::unique_ptr<SmBSplineSurface> patch(new (context) SmBSplineSurface(
            nu - 1, nv - 1, p, q, u.size() - 1, v.size() - 1, rows.data(), u.data(), v.data()));
        const auto                              start = Clock::now();
        const unsigned a = du + su, b = dv + sv, m = 4 * a + 1, n = 4 * b + 1;
        auto ku = Space(a, du, u.front(), u.back()), kv = Space(b, dv, v.front(), v.back());
        auto x = Space(m, 1, u.front(), u.back()), y = Space(n, 1, v.front(), v.back());
        std::vector<NL_POINT> block(a * n), line(m), poles(a * b);
        for (unsigned j = 0; j < n; ++j) {
            for (unsigned i = 0; i < m; ++i) {
                if (N_SrfEvalPt(
                        patch->GetGwNurbPointer(),
                        x[i + 1],
                        y[j + 1],
                        NL_LEFT,
                        NL_LEFT,
                        &line[i])) {
                    return 3;
                }
            }
            if (!Fit(line, x, ku, a, du, block.data() + j, n)) {
                return 4;
            }
        }
        line.resize(n);
        for (unsigned i = 0; i < a; ++i) {
            std::copy_n(block.data() + i * n, n, line.begin());
            if (!Fit(line, y, kv, b, dv, poles.data() + i * b, 1)) {
                return 5;
            }
        }
#else
        std::vector<glm::dvec4> poles(nu * nv);
        for (unsigned i = 0; i < nu; ++i) {
            for (unsigned j = 0; j < nv; ++j) {
                auto& h = poles[i + j * nu];
                std::cin >> h.x >> h.y >> h.z;
                h.w = 1.;
            }
        }
        if (!std::cin) {
            return 2;
        }
        const Tensor input{
            {Basis::Create(p, u).value(), Basis::Create(q, v).value()},
            std::move(poles)
        };
        const auto start = Clock::now();
        const auto fit   = Detail::RefitNet(
            input,
            {Detail::RefitSpace(input.basis_[0].Range(), du, su).value(),
               Detail::RefitSpace(input.basis_[1].Range(), dv, sv).value()});
        if (!fit) {
            return 6;
        }
        const auto ku = fit->basis_[0].Knots(), kv = fit->basis_[1].Knots();
#endif
        if (timing) {
            std::cout << std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start)
                             .count()
                      << '\n';
            continue;
        }
        for (double t : ku) {
            std::cout << t << ' ';
        }
        for (double t : kv) {
            std::cout << t << ' ';
        }
#ifdef TS_REFERENCE_SMLIB
        for (const auto& h : poles) {
            std::cout << h.x << ' ' << h.y << ' ' << h.z << ' ';
        }
#else
        for (unsigned i = 0; i < du + su; ++i) {
            for (unsigned j = 0; j < dv + sv; ++j) {
                const auto& h = fit->controls_[i + (du + su) * j];
                std::cout << h.x << ' ' << h.y << ' ' << h.z << ' ';
            }
        }
        const auto bound = Detail::NetDistance(input, *fit);
        if (!bound || !Check(input, *fit, *bound)) {
            return 7;
        }
        std::cout << *bound;
#endif
        std::cout << '\n';
    }
}

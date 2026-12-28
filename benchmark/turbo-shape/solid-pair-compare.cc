/**
 * @file solid-pair-compare.cc
 * @brief Generates identical bounded NURBS pair queries for SMLib and the local kernel.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>
#include <SmSolutionArray.h>
#else
#include "solid/query/roll-chart.h"
#endif

namespace {

using Pole   = std::array<double, 4>;
using Net    = std::array<Pole, 16>;
using Result = std::array<double, 5>;
using Clock  = std::chrono::steady_clock;

/**
 * @brief Rejects a failed fixture invariant even in optimized builds.
 * @param condition Expected test predicate.
 */
void Check(bool condition) {
    if (!condition) {
        throw std::runtime_error("surface pair invariant");
    }
}

/**
 * @brief Computes the Bernstein polynomial for a single control.
 * @param degree Polynomial degree from one through three.
 * @param i Zero-based control.
 * @param t Native parameter.
 * @return Basis value independent of either evaluator.
 */
double Bernstein(unsigned degree, unsigned i, double t) {
    double value = (i == 0 || i == degree) ? 1. : double(degree);
    for (unsigned j = 0; j < degree; ++j) {
        value *= j < i ? t : 1. - t;
    }
    return value;
}

/**
 * @brief Checks the reported distance against independent tensor sums.
 * @param net Weighted U-fast controls.
 * @param p U degree.
 * @param q V degree.
 * @param u Solved U.
 * @param v Solved V.
 * @return Cartesian sample with homogeneous division.
 */
std::array<double, 3> Sample(const Net& net, unsigned p, unsigned q, double u, double v) {
    Pole sum{};
    for (unsigned j = 0; j <= q; ++j) {
        for (unsigned i = 0; i <= p; ++i) {
            const double weight = Bernstein(p, i, u) * Bernstein(q, j, v);
            for (int k = 0; k < 4; ++k) {
                sum[k] += net[j * (p + 1) + i][k] * weight;
            }
        }
    }
    return {sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3]};
}

}

/**
 * @brief Emits one record per solve, including explicit failures and exact double encodings.
 * @param argc Argument count.
 * @param argv Number of cases and optional first case identifier or --mitres for captured tensors
 * and --rolls for cylindrical charts.
 * @return Zero after all independent geometry checks.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    const unsigned count    = argc > 1 ? std::stoul(argv[1]) : 1000;
    const bool     rolls    = argc > 2 && std::string(argv[2]) == "--rolls";
    const bool     captured = rolls || (argc > 2 && std::string(argv[2]) == "--mitres");
#ifdef TS_REFERENCE_SMLIB
    Check(!rolls);
#endif
    const unsigned           begin = argc > 2 && !captured ? std::stoul(argv[2]) : 0;
    std::chrono::nanoseconds elapsed{};
#ifdef TS_REFERENCE_SMLIB
    SmContext            context;
    constexpr std::array modes{
        SM_SO_NORMALIZE, SM_SO_MINIMIZE, SM_SO_MAXIMIZE, SM_SO_3D_SIGNED_DIRECTED_MINIMIZE};
#else
    using namespace XOS::TS::Solid;
    constexpr std::array modes{
        SurfacePairMode::NORMAL,
        SurfacePairMode::MINIMUM,
        SurfacePairMode::MAXIMUM,
        SurfacePairMode::DIRECTED};
#endif
    for (unsigned k = 0; k < count; ++k) {
        const auto     id   = begin + k;
        const unsigned mode = captured ? 0 : id % 4, family = captured ? 1 : (id / 4) % 6;
        std::uint64_t  state = (std::uint64_t(id / 4) + 1) * 0x9e3779b97f4a7c15ULL;
        auto           next  = [&]() {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return double(state >> 11) * 0x1p-53;
        };
        const unsigned p     = family <= 1 ? 1 : family == 4 ? 3 : 2;
        const unsigned q     = family == 0 ? 1 : family == 4 ? 3 : 2;
        const double   shift = (next() > .5 ? 1. : -1.) * (.2 + next());
        const double   lo = family == 5 ? .15 : 0., hi = family == 5 ? .78 : 1.;
        const double   span = hi - lo;
        std::array     seed{
            lo + span * next(), lo + span * next(), lo + span * next(), lo + span * next()};
        const double dx = family == 0 ? 0. : next() - .5, dy = family == 0 ? 0. : next() - .5;
        const double dz = next() > .5 ? 2. : -.5;
        const double r = .25 + .6 * next(), s = .1 + .15 * next();
        if (family == 0) {
            seed[2] = seed[0];
            seed[3] = seed[1];
        } else if (family == 1) {
            seed = {.5 + r / 4., next() * .02, .5 + s / 4., next() * .02};
        } else if (family == 2) {
            seed[2] = seed[0] + (0.5 - seed[0]) * 1.e-6;
            seed[3] = seed[1] + (0.5 - seed[1]) * 1.e-6;
        }
        std::array<Net, 2> nets{};
        for (unsigned side = 0; side < 2; ++side) {
            for (unsigned j = 0; j <= q; ++j) {
                for (unsigned i = 0; i <= p; ++i) {
                    double x = double(i) / p, y = double(j) / q, z = side * shift, w = 1.;
                    if (family == 1) {
                        const auto radius = side ? s : r;
                        x                 = 4. * x - 2.;
                        y                 = j == 0 ? radius : 0.;
                        z                 = j == 2 ? radius : 0.;
                        w                 = j == 1 ? std::sqrt(.5) : 1.;
                        if (side) {
                            std::swap(x, y);
                        }
                    } else if (family >= 2) {
                        if (family == 2) {
                            z *= 1.e-7;
                        }
                        const auto sign = side ? (shift > 0. ? 1. : -1.) : (shift > 0. ? -1. : 1.);
                        z +=
                            sign * (.2 + .4 * next()) * ((x - .5) * (x - .5) + (y - .5) * (y - .5));
                        if (family == 2 && side) {
                            z = nets[0][j * (p + 1) + i][2] + shift * 1.e-7;
                        }
                        if (family >= 4) {
                            x += .16 * (next() - .5);
                            y += .16 * (next() - .5);
                            w = .7 + .6 * next();
                        }
                    }
                    nets[side][j * (p + 1) + i] = {x * w, y * w, z * w, w};
                }
            }
        }
        std::array low{lo, lo, lo, lo}, high{hi, hi, hi, hi};
        if (captured) {
            for (unsigned side = 0; side < 2; ++side) {
                const auto offset = 2 * side;
                std::cin >> low[offset] >> low[offset + 1] >> high[offset] >> high[offset + 1] >>
                    seed[offset] >> seed[offset + 1];
                for (unsigned i = 0; i < 6; ++i) {
                    for (auto& coordinate : nets[side][i]) {
                        std::cin >> coordinate;
                    }
                }
            }
            Check(bool(std::cin));
        }
        Result hit{};
        bool   found = false;
#ifdef TS_REFERENCE_SMLIB
        auto make = [&](const Net& net) {
            std::array<gw_CPOINT, 16> controls{};
            std::array<gw_CPOINT*, 4> rows{};
            for (unsigned i = 0; i <= p; ++i) {
                rows[i] = controls.data() + i * (q + 1);
                for (unsigned j = 0; j <= q; ++j) {
                    const auto& a = net[j * (p + 1) + i];
                    auto&       v = rows[i][j];
                    v.x           = a[0];
                    v.y           = a[1];
                    v.z           = a[2];
                    v.w           = a[3];
                }
            }
            std::array<double, 8> u{}, v{};
            std::fill(u.begin() + p + 1, u.end(), 1.);
            std::fill(v.begin() + q + 1, v.end(), 1.);
            return std::unique_ptr<SmBSplineSurface>(new (context) SmBSplineSurface(
                p, q, p, q, 2 * p + 1, 2 * q + 1, rows.data(), u.data(), v.data()));
        };
        const auto       a = make(nets[0]), b = make(nets[1]);
        const SmSurface& patch = *a;
        const SmExtent2d box(low[0], low[1], high[0], high[1]),
            other(low[2], low[3], high[2], high[3]);
        const SmVector3d direction(dx, dy, dz);
        SmSolution       solution;
        SmBoolean        ok     = FALSE;
        const auto       start  = Clock::now();
        const auto       status = patch.LocalSurfaceSolve(
            box,
            *b,
            other,
            modes[mode],
            4.e-5,
            nullptr,
            &direction,
            SmPoint2d(seed[0], seed[1]),
            SmPoint2d(seed[2], seed[3]),
            ok,
            solution);
        elapsed += Clock::now() - start;
        Check(status == SM_SUCCESS);
        found = ok;
        if (found) {
            for (int i = 0; i < 4; ++i) {
                hit[i] = solution.m_vStart[i];
            }
            hit[4] = solution.m_vStart.m_dSolutionValue;
        }
#else
        auto make = [&](const Net& net) {
            Tensor data{
                {*Basis::Uniform(p), *Basis::Uniform(q)},
                {}
            };
            data.controls_.reserve((p + 1) * (q + 1));
            for (unsigned i = 0; i < (p + 1) * (q + 1); ++i) {
                const auto& a = net[i];
                data.controls_.emplace_back(a[0], a[1], a[2], a[3]);
            }
            return Surface::Nurbs(std::move(data));
        };
        const auto a = make(nets[0]), b = make(nets[1]);
        Check(a && b);
        SurfaceSeed first{
            a, {seed[0], seed[1]}
        },
            second{b, {seed[2], seed[3]}};
        if (family == 5 || captured) {
            first.bounds_  = std::array{glm::dvec2(low[0], high[0]), glm::dvec2(low[1], high[1])};
            second.bounds_ = std::array{glm::dvec2(low[2], high[2]), glm::dvec2(low[3], high[3])};
        }
        if (k == 0) {
            const auto   directed = SurfacePairMode::DIRECTED;
            const double nan      = std::numeric_limits<double>::quiet_NaN();
            Check(!SolveSurfacePair(first, second, directed));
            Check(!SolveSurfacePair(first, second, directed, {nan, 1., 0.}));
            Check(!SolveSurfacePair(
                {
                    a, {nan, .1}
            },
                second));
            Check(!SolveSurfacePair(
                first,
                {
                    b, {1.1, .5}
            }));
            Check(!SolveSurfacePair(
                {
                    Surface::Plane(), {0., 0.}
            },
                second));
            Check(!SolveSurfacePair(
                first,
                {
                    Surface{},
                    {0., 0.}
            }));
            auto flat    = first;
            flat.bounds_ = std::array{glm::dvec2(.5, .5), glm::dvec2(0., 1.)};
            Check(!SolveSurfacePair(flat, second));
        }
        std::array<Detail::RollChart, 2> charts{};
        if (rolls) {
            for (auto& chart : charts) {
                const auto read = [](glm::dvec3& v) { std::cin >> v.x >> v.y >> v.z; };
                read(chart.cylinder_.origin_);
                read(chart.cylinder_.du_);
                read(chart.cylinder_.dv_);
                read(chart.axis_);
                std::cin >> chart.radius_ >> chart.length_ >> chart.degrees_;
                read(chart.polar_.origin_);
                read(chart.polar_.du_);
                read(chart.polar_.dv_);
            }
            Check(bool(std::cin));
        }
        const auto start  = Clock::now();
        const auto answer = rolls ? Detail::SolveRollPair(first, second, charts[0], charts[1])
                                  : SolveSurfacePair(first, second, modes[mode], {dx, dy, dz});
        elapsed += Clock::now() - start;
        found = bool(answer);
        if (found) {
            hit = {
                answer->first_.x,
                answer->first_.y,
                answer->second_.x,
                answer->second_.y,
                answer->distance_};
        }
#endif
        if (found) {
            for (int i = 0; i < 4; ++i) {
                Check(hit[i] >= low[i] && hit[i] <= high[i]);
            }
            /*
             * The analytic roll maps parameters within its endpoint tolerance
             * to the exact polar end. Sample that same section independently.
             */
            const auto polar = [rolls](double t) {
                if (rolls && (t <= 1.e-12 || t >= 1. - 1.e-12)) {
                    return std::round(t);
                }
                return t;
            };
            const auto u        = Sample(nets[0], p, q, hit[0], polar(hit[1]));
            const auto v        = Sample(nets[1], p, q, hit[2], polar(hit[3]));
            double     distance = std::hypot(v[0] - u[0], v[1] - u[1], v[2] - u[2]);
            if (mode == 3 && (v[0] - u[0]) * dx + (v[1] - u[1]) * dy + (v[2] - u[2]) * dz < 0.) {
                distance = -distance;
            }
            Check(std::abs(distance - hit[4]) < 1.e-12);
        }
        if (family == 0 && mode != 3) {
            Check(found && std::abs(hit[4] - std::abs(shift)) < 1.e-12);
        }
        std::cout << id << ' ' << found;
        if (found) {
            for (const auto x : hit) {
                std::cout << ' ' << std::bit_cast<std::uint64_t>(x);
            }
        }
        std::cout << '\n';
    }
    std::cerr << elapsed.count() << '\n';
}

/**
 * @file smlib-lines.cc
 * @brief Runs the original SMLib surface solver on the biquadratic roof fixture.
 */

#include "bounded-lines.h"
#include "line-jets.h"

#include <algorithm>
#include <stdexcept>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>
#include <SmSolutionArray.h>
#include <SmLine.h>

/**
 * @brief Collects signed single solutions on the natural parameter domain.
 * @param argc Argument count.
 * @param argv Optional --line-ranges emits both ends of each range instead of isolated hits.
 * @return Nonzero on malformed input.
 */
int main(int argc, char** argv) {
    const std::string_view mode  = argc == 2 ? argv[1] : "";
    const int              fixed = mode == "--iso-u" ? 0 : mode == "--iso-v" ? 1 : -1;
    if (fixed >= 0 || mode == "--line-jets") {
        SmContext context;
        return LineTests::Jets([&](unsigned p, unsigned q, auto& a, auto& b, const auto& poles) {
            const auto              width = a.size() - p - 1, height = b.size() - q - 1;
            std::vector<gw_CPOINT>  net(poles.size());
            std::vector<gw_CPOINT*> rows(width);
            for (unsigned i = 0; i < width; ++i) {
                rows[i] = net.data() + i * height;
                for (unsigned j = 0; j < height; ++j) {
                    const auto& [x, y, z, w] = poles[i * height + j];
                    auto& pole               = rows[i][j];
                    pole.x                   = x;
                    pole.y                   = y;
                    pole.z                   = z;
                    pole.w                   = w;
                }
            }
            auto surface = std::unique_ptr<SmBSplineSurface>(new (context) SmBSplineSurface(
                width - 1,
                height - 1,
                p,
                q,
                a.size() - 1,
                b.size() - 1,
                rows.data(),
                a.data(),
                b.data()));
            return [s = std::move(surface), fixed](double u, double v, bool second) {
                if (fixed >= 0) {
                    std::array<SmVector3d, 6> values{};
                    const SmSurface&          patch = *s;
                    if (second || patch.Evaluate(
                                      {u, v},
                                      fixed ? 2 : 0,
                                      fixed ? 0 : 2,
                                      true,
                                      true,
                                      false,
                                      values.data(),
                                      false) != SM_SUCCESS) {
                        throw std::runtime_error("SMLib isoparametric evaluation");
                    }
                    return values;
                }
                SmPoint3d  point;
                SmVector3d du, dv, duu(0., 0., 0.), duv(0., 0., 0.), dvv(0., 0., 0.);
                const auto status =
                    second ? s->Evaluate2ndDerivatives(
                                 {u, v}, true, true, point, du, dv, duv, duu, dvv)
                           : s->Evaluate1stDerivatives({u, v}, true, true, point, du, dv);
                if (status != SM_SUCCESS) {
                    throw std::runtime_error("SMLib derivative evaluation");
                }
                return std::array<SmVector3d, 6>{
                    SmVector3d(point.x, point.y, point.z), du, dv, duu, duv, dvv};
            };
        });
    }
    const bool ranges = argc == 2 && std::string_view(argv[1]) == "--line-ranges";
    gw_CPOINT  net[3][3]{};
    gw_CPOINT* rows[]{net[0], net[1], net[2]};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            auto& p = net[i][j];
            p.x     = 2. * i;
            p.y     = 1.5 * j;
            p.z     = i == 1 && j == 1 ? 4. : 2.;
            p.w     = 1.;
        }
    }
    double                                  knots[]{0., 0., 0., 1., 1., 1.};
    SmContext                               context;
    const std::unique_ptr<SmBSplineSurface> surface(
        new (context) SmBSplineSurface(2, 2, 2, 2, 5, 5, rows, knots, knots));
    const SmExtent2d domain(0., 0., 1., 1.);
    std::cout << std::setprecision(17);
    unsigned   id;
    SmPoint3d  origin;
    SmVector3d d;
    if (argc == 2 && std::string_view(argv[1]) == "--bounded-lines") {
        return LineTests::Bounded([&](const auto& poles) {
            for (int j = 0; j < 3; ++j) {
                for (int i = 0; i < 3; ++i) {
                    const auto& p = poles[3 * j + i];
                    auto&       h = net[i][j];
                    h.x           = p[0];
                    h.y           = p[1];
                    h.z           = p[2];
                }
            }
            auto patch = std::unique_ptr<SmBSplineSurface>(
                new (context) SmBSplineSurface(2, 2, 2, 2, 5, 5, rows, knots, knots));
            return [s = std::move(patch)](const auto& q, auto& hits) {
                const SmPoint3d start(q[0], q[1], q[2]);
                SmVector3d      direction(q[3], q[4], q[5]);
                direction = direction / direction.Length();
                const SmExtent2d bounds(q[6], q[7], q[8], q[9]);
                const SmExtent1d interval(q[10], q[11]);
                SmSolutionArray  answers;
                if (s->GlobalLineIntersect(
                        bounds,
                        start,
                        direction,
                        q[10] < q[11] ? &interval : nullptr,
                        q[12] != 0.,
                        1.e-5,
                        answers) != SM_SUCCESS) {
                    return false;
                }
                const auto emit = [&](double kind, const auto& answer) {
                    const auto p = start + direction * answer[0];
                    hits.push_back({kind, answer[0], p.x, p.y, p.z, answer[1], answer[2]});
                };
                for (unsigned i = 0; i < answers.GetSize(); ++i) {
                    const auto& h = answers[i];
                    if (h.m_eSolutionType == SM_ST_RANGE_OF_VALUES) {
                        emit(1., h.m_vStart);
                        emit(2., h.m_vEnd);
                    } else {
                        emit(0., h.m_vStart);
                    }
                }
                return true;
            };
        });
    }
    if (argc == 2 && std::string_view(argv[1]) == "--roof-lines") {
        while (std::cin >> id >> origin.x >> origin.y >> origin.z >> d.x >> d.y >> d.z) {
            for (int j = 0; j < 3; ++j) {
                for (int i = 0; i < 3; ++i) {
                    auto& p = net[i][j];
                    if (!(std::cin >> p.x >> p.y >> p.z)) {
                        return 1;
                    }
                }
            }
            const std::unique_ptr<SmBSplineSurface> patch(
                new (context) SmBSplineSurface(2, 2, 2, 2, 5, 5, rows, knots, knots));
            SmSolutionArray answers;
            d = d / d.Length();
            if (patch->GlobalLineIntersect(domain, origin, d, nullptr, false, 1.e-5, answers) !=
                SM_SUCCESS) {
                return 1;
            }
            std::cout << id;
            for (unsigned j = 0; j < answers.GetSize(); ++j) {
                if (answers[j].m_eSolutionType == SM_ST_SINGLE_VALUE) {
                    const auto& p = answers[j].m_vStart;
                    std::cout << ' ' << p[0] << ' ' << p[1] << ' ' << p[2];
                }
            }
            std::cout << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--point-local") {
        SmPoint2d seed, low, high;
        while (std::cin >> id >> origin.x >> origin.y >> origin.z >> seed.x >> seed.y >> low.x >>
               low.y >> high.x >> high.y) {
            SmBoolean        found = FALSE;
            SmSolution       result;
            const SmExtent2d bounds(low.x, low.y, high.x, high.y);
            if (surface->LocalPointSolve(bounds, SM_SO_MINIMIZE, origin, seed, found, result) !=
                SM_SUCCESS) {
                return 1;
            }
            std::cout << id;
            if (found) {
                std::cout << ' ' << result.m_vStart[0] << ' ' << result.m_vStart[1] << ' '
                          << result.m_vStart.m_dSolutionValue;
            }
            std::cout << '\n';
        }
        return 0;
    }
    const bool projected = argc == 2 && std::string_view(argv[1]) == "--line-projected";
    if (projected || (argc == 2 && std::string_view(argv[1]) == "--line-local")) {
        const SmExtent1d interval = projected ? SmExtent1d(-15.37, 16.125) : SmExtent1d(-16., 16.);
        double           t, u, v;
        while (std::cin >> id >> origin.x >> origin.y >> origin.z >> d.x >> d.y >> d.z >> t >> u >>
               v) {
            SmLine     line(origin, d, 3, FALSE, &context);
            SmBoolean  found = FALSE;
            SmPoint2d  uv;
            double     result, error;
            const auto attempt = [&](const SmPoint2d& start, double at) {
                return surface->LocalCurveIntersect(
                           domain, line, interval, 1.e-5, start, at, found, uv, result, error) ==
                       SM_SUCCESS;
            };
            if (projected) {
                const auto                      center = domain.Evaluate(.5, .5);
                constexpr std::array<double, 3> kFractions{.5, .1, .9};
                bool                            outside = true;
                for (double fraction : kFractions) {
                    const double at    = interval.Evaluate(fraction);
                    const auto   point = origin + at * d;
                    SmPoint2d    start;
                    if (surface->DropPointsToTangentPlane(center, TRUE, TRUE, 1, &point, &start) !=
                        SM_SUCCESS) {
                        return 1;
                    }
                    const double slack =
                        fraction == .5 ? SM_EFF_ZERO * (1. + domain.GetSize().GetMaxDimension())
                                       : 0.;
                    if (domain.ContainsPoint2d(start, slack)) {
                        outside = false;
                        if (!attempt(start, at)) {
                            return 1;
                        }
                        break;
                    }
                    if (fraction == kFractions.back() && !attempt(domain.ClampPoint2d(start), at)) {
                        return 1;
                    }
                }
                if (outside) {
                    for (double fraction : kFractions) {
                        if (!found && !attempt(center, interval.Evaluate(fraction))) {
                            return 1;
                        }
                    }
                }
            } else if (!attempt({u, v}, t)) {
                return 1;
            }
            std::cout << id;
            if (found) {
                std::cout << ' ' << result << ' ' << uv.x << ' ' << uv.y << ' ' << error;
            }
            std::cout << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    while (std::cin >> id >> origin.x >> origin.y >> origin.z >> d.x >> d.y >> d.z) {
        d = d / d.Length();
        SmSolutionArray answers;
        const auto      before = std::chrono::steady_clock::now();
        const auto      status =
            surface->GlobalLineIntersect(domain, origin, d, nullptr, false, 1.e-5, answers);
        const auto                         duration = std::chrono::steady_clock::now() - before;
        std::vector<std::array<double, 3>> hits;
        for (unsigned i = 0; i < answers.GetSize(); ++i) {
            if (ranges && answers[i].m_eSolutionType == SM_ST_RANGE_OF_VALUES) {
                const auto& start = answers[i].m_vStart;
                const auto& end   = answers[i].m_vEnd;
                hits.push_back({start[0], start[1], start[2]});
                hits.push_back({end[0], end[1], end[2]});
            } else if (!ranges && answers[i].m_eSolutionType == SM_ST_SINGLE_VALUE) {
                const auto& start = answers[i].m_vStart;
                hits.push_back({start[0], start[1], start[2]});
            }
        }
        std::sort(hits.begin(), hits.end());
        std::cout << id << ' '
                  << std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count() << ' ';
        if (status != SM_SUCCESS) {
            std::cout << "-1\n";
            continue;
        }
        std::cout << hits.size();
        for (const auto& [t, u, v] : hits) {
            const auto p = origin + d * t;
            std::cout << ' ' << t << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << u << ' ' << v;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @file solid-projection-compare.cc
 * @brief Compares local curve extrema and global projections in independent executables.
 */

#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
#include <SmSolutionArray.h>
#else
#include <solid/curve/closest.h>
#endif

namespace {
#ifdef TS_REFERENCE_SMLIB
using Pole  = NL_CPOINT;
using Point = SmPoint3d;
#else
using namespace XOS::TS::Solid;
using Pole  = glm::dvec4;
using Point = glm::dvec3;
#endif

/**
 * @brief Replays one bounded projection query on a weighted spline.
 * @param input Text fixtures in homogeneous coordinates.
 * @param output Fixed-size status, parameter, distance and position records.
 * @param degree Polynomial degree.
 * @param count Number of control points.
 * @param elapsed Accumulated query duration in nanoseconds by operation.
 * @return True for a complete row.
 */
bool Replay(
    std::istream&          input,
    std::ostream&          output,
    unsigned               degree,
    unsigned               count,
    std::array<double, 4>& elapsed) {
    if (!degree || degree > 16 || count <= degree || count > 256) {
        return false;
    }
    std::vector<double> knots(count + degree + 1);
    std::vector<Pole>   poles(count);
    for (auto& u : knots) {
        input >> u;
    }
    for (auto& h : poles) {
        input >> h.x >> h.y >> h.z >> h.w;
    }
    double   a, b, seed;
    unsigned kind;
    Point    target;
    if (!(input >> target.x >> target.y >> target.z >> a >> b >> seed >> kind) ||
        kind >= elapsed.size()) {
        return false;
    }

    using Clock = std::chrono::steady_clock;
    std::array<double, 6> data{};
#ifdef TS_REFERENCE_SMLIB
    static SmContext                      context;
    NL_KNOTVECTOR                         k{NL_INDEX(knots.size() - 1), knots.data()};
    NL_CPOLYGON                           p{NL_INDEX(count - 1), poles.data()};
    NL_CURVE                              curve{&p, NL_DEGREE(degree), &k};
    const std::unique_ptr<SmBSplineCurve> spline(new (context) SmBSplineCurve(&curve, 3, TRUE));
    const auto                            begin = Clock::now();
    SmBoolean                             found = FALSE;
    if (kind == 3) {
        if (spline->DropPoint(
                spline->GetNaturalInterval(),
                target,
                nullptr,
                1.e-5,
                nullptr,
                found,
                data[1],
                data[2],
                SM_SO_MINIMIZE) != SM_SUCCESS) {
            data  = {-1.};
            found = FALSE;
        }
    } else {
        constexpr std::array kModes{SM_SO_MINIMIZE, SM_SO_MAXIMIZE, SM_SO_NORMALIZE};
        SmSolution           answer;
        if (spline->LocalPointSolve(
                SmExtent1d(a, b),
                kModes[kind],
                target,
                nullptr,
                nullptr,
                nullptr,
                seed,
                found,
                answer) != SM_SUCCESS) {
            data  = {-1.};
            found = FALSE;
        }
        if (found) {
            data[1] = answer.m_vStart[0];
            data[2] = answer.m_vStart.m_dSolutionValue;
        }
    }
    if (!found && data[0] == 0.) {
        data = {};
    }
    if (found) {
        Point position;
        if (spline->EvaluatePoint(data[1], position) != SM_SUCCESS) {
            return false;
        }
        data[0] = 1.;
        data[3] = position.x;
        data[4] = position.y;
        data[5] = position.z;
    }
#else
    const auto basis = Basis::Create(degree, knots);
    if (!basis) {
        return false;
    }
    const auto spline = Curve::Create(*basis, poles);
    if (!spline) {
        return false;
    }
    const auto           begin = Clock::now();
    constexpr std::array kModes{
        CurveExtremumMode::Minimum, CurveExtremumMode::Maximum, CurveExtremumMode::Normal};
    const auto result =
        kind == 3
            ? ProjectCurvePoint(*spline, target)
            : CurveProjection{
                  true, LocalCurvePoint(*spline, target, seed, kModes[kind], glm::dvec2(a, b))};
    const auto& answer = result.point_;
    if (!result.completed_) {
        data = {-1.};
    } else if (answer) {
        const auto& p = answer->point_;
        data          = {1., answer->parameter_, answer->distance_, p.x, p.y, p.z};
    }
#endif
    elapsed[kind] += std::chrono::duration<double, std::nano>(Clock::now() - begin).count();
#ifndef TS_REFERENCE_SMLIB
    if (kind == 3) {
        const auto point = ClosestPoint(*spline, target);
        if (bool(point) != bool(answer)) {
            return false;
        }
        if (point) {
            const auto&      p = point->point_;
            const std::array check{1., point->parameter_, point->distance_, p.x, p.y, p.z};
            if (std::memcmp(check.data(), data.data(), sizeof(data)) != 0) {
                return false;
            }
        }
    }
#endif
    output.write(reinterpret_cast<const char*>(data.data()), sizeof(data));
    return bool(output);
}
}

/**
 * @brief Processes a stream of projection cases.
 * @param argc Argument count.
 * @param argv Text input and binary output paths.
 * @return Nonzero on malformed input or failed evaluation.
 */
int main(int argc, char** argv) {
    if (argc != 3) {
        return 2;
    }
    std::ifstream input(argv[1]);
    std::ofstream output(argv[2], std::ios::binary);
    if (!input || !output) {
        return 2;
    }
    std::array<double, 4> elapsed{};
    unsigned              degree, count;
    while (input >> degree >> count) {
        if (!Replay(input, output, degree, count, elapsed)) {
            return 1;
        }
    }
    for (double time : elapsed) {
        std::cout << std::fixed << time << '\n';
    }
    return input.eof() && output.flush() ? 0 : 1;
}

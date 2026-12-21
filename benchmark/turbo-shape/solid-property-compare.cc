/**
 * @file solid-property-compare.cc
 * @brief Replays polynomial and rational curve properties against independently linked SMLib.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <array>
#include <chrono>
#include <cstdint>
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
#include <solid/curve/property.h>
#endif

namespace {
#ifdef TS_REFERENCE_SMLIB
using Pole = NL_CPOINT;
#else
using namespace XOS::TS::Solid;
using Pole = glm::dvec4;
#endif

/**
 * @brief Reads an exact native double array without decimal roundtrips.
 * @param input Binary fixture stream.
 * @param values Contiguous double storage to fill.
 * @return True when all requested bytes are available.
 */
bool Read(std::istream& input, auto& values) {
    return bool(input.read(reinterpret_cast<char*>(values.data()), values.size() * sizeof(double)));
}

/**
 * @brief Writes status, parameter, actual objective and original solver value for both searches.
 * @param input Binary input containing degree, count and representation.
 * @param output Fixed-width records.
 * @return True on complete input and output.
 */
bool Replay(std::istream& input, std::ostream& output) {
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#endif
    std::array<std::uint32_t, 3> header{};
    double                       elapsed = 0.;
    while (input.read(reinterpret_cast<char*>(header.data()), sizeof(header))) {
        const auto [degree, count, polynomial] = header;
        if (!degree || degree > 16 || count <= degree || count > 256 ||
            (polynomial && (degree != 3 || count != 4))) {
            return false;
        }
        std::vector<double>   knots(count + degree + 1);
        std::vector<Pole>     poles(count);
        std::array<double, 3> station{};
        if (!Read(input, knots)) {
            return false;
        }
        for (auto& h : poles) {
            std::array<double, 4> row{};
            if (!Read(input, row)) {
                return false;
            }
            h.x = row[0];
            h.y = row[1];
            h.z = row[2];
#ifdef TS_REFERENCE_SMLIB
            h.w = polynomial ? NL_NOW : row[3];
#else
            h.w = row[3];
#endif
        }
        if (!Read(input, station)) {
            return false;
        }
        const auto [a, b, seed] = station;
#ifdef TS_REFERENCE_SMLIB
        NL_KNOTVECTOR                         k{NL_INDEX(knots.size() - 1), knots.data()};
        NL_CPOLYGON                           p{NL_INDEX(count - 1), poles.data()};
        NL_CURVE                              source{&p, NL_DEGREE(degree), &k};
        const std::unique_ptr<SmBSplineCurve> curve(new (context) SmBSplineCurve(&source, 3, TRUE));
#else
        const auto basis = Basis::Create(degree, knots);
        if (!basis) {
            return false;
        }
        const auto curve = Curve::Create(*basis, poles);
        if (!curve) {
            return false;
        }
        SpatialCubic cubic{};
        if (polynomial) {
            for (unsigned j = 0; j < 4; ++j) {
                cubic[j] = glm::dvec3(poles[j]);
            }
        }
#endif
        for (bool radius : {false, true}) {
            std::array<double, 4> record{};
            const auto            start = std::chrono::steady_clock::now();
#ifdef TS_REFERENCE_SMLIB
            const auto mode =
                radius ? SM_CP_MINIMIZE_RADIUS_OF_CURVATURE : SM_CP_MINIMIZE_FIRST_DERIVATIVE;
            SmSolution result;
            SmBoolean  found = FALSE;
            if (curve->LocalPropertyAnalysis(
                    SmExtent1d(a, b), mode, seed, nullptr, nullptr, found, result) == SM_SUCCESS &&
                found) {
                const double t = result.m_vStart[0];
                SmVector3d   row[4];
                if (curve->Evaluate(t, radius ? 3 : 2, TRUE, row, FALSE) != SM_SUCCESS) {
                    return false;
                }
                const double speed = row[1].Length();
                const double value = radius ? speed * speed * speed / (row[1] * row[2]).Length()
                                            : row[1].Dot(row[1]);
                record             = {1., t, value, result.m_vStart.m_dSolutionValue};
            }
#else
            const auto mode   = radius ? CurveProperty::RADIUS : CurveProperty::SPEED_SQUARED;
            const auto result = polynomial
                                    ? LocalCubicMinimum(cubic, mode, seed, {a, b})
                                    : LocalCurveMinimum(*curve, mode, seed, glm::dvec2(a, b));
            if (result) {
                record = {1., result->parameter_, result->value_, result->solver_value_};
            }
#endif
            elapsed +=
                std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start)
                    .count();
            output.write(reinterpret_cast<const char*>(record.data()), sizeof(record));
        }
    }
    std::cout << elapsed << '\n';
    return input.eof() && !input.gcount() && output.flush();
}
}

/**
 * @brief Executes the binary property comparison.
 * @param argc Program name and two paths.
 * @param argv Input and output files.
 * @return Zero when every record was processed.
 */
int main(int argc, char** argv) {
    if (argc != 3) {
        return 1;
    }
    std::ifstream input(argv[1], std::ios::binary);
    std::ofstream output(argv[2], std::ios::binary);
    return input && output && Replay(input, output) ? 0 : 2;
}

/**
 * @file solid-end-fit-compare.cc
 * @brief Replays clamped interpolation and endpoint constraints against a separate SMLib build.
 */

#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#else
#include <solid/nurbs/interpolate.h>
#endif

namespace {
#ifdef TS_REFERENCE_SMLIB
using Point = NL_POINT;
using Pole  = NL_CPOINT;
#else
using namespace XOS::TS::Solid;
using Point = glm::dvec3;
using Pole  = glm::dvec4;
#endif

/**
 * @brief Emits the solved spline in a fixed layout with explicit unit weights.
 * @param output Destination binary stream.
 * @param knots Full knot vector.
 * @param controls Ordered projective controls.
 */
void Write(std::ostream& output, std::span<const double> knots, std::span<const Pole> controls) {
    output.put(1);
    output.write(reinterpret_cast<const char*>(knots.data()), knots.size_bytes());
    for (const auto& h : controls) {
#ifdef TS_REFERENCE_SMLIB
        const double w = h.w == NL_NOW ? 1. : h.w;
#else
        const double w = h.w;
#endif
        const std::array data{h.x, h.y, h.z, w};
        output.write(reinterpret_cast<const char*>(data.data()), sizeof(data));
    }
}

/**
 * @brief Reads one input and times the kernel call, including automatic knot generation.
 * @param input Fixture stream.
 * @param output Complete solutions and failure flags.
 * @param header Point count, degree, fit type and parameterization.
 * @param checks Optional local stream for positional acceptance flags.
 * @param elapsed Accumulated nanoseconds.
 * @return True if the record was read and written in full.
 */
bool Replay(
    std::istream&                       input,
    std::ostream&                       output,
    const std::array<std::uint32_t, 4>& header,
    std::ostream*                       checks,
    std::int64_t&                       elapsed) {
    const auto [count, p, kind, method] = header;
    if (count < 2 || count > 4096 || p < 1 || p > 16 || kind > 10 || method > 2 ||
        (kind == 0) != (p == 1)) {
        return false;
    }
    const bool weighted = (kind >= 6 && kind <= 8) || kind == 10;
    const bool both     = kind == 3 || kind == 6;
    const bool initial  = kind == 4 || kind == 7;
    const auto size     = count + (kind && kind < 9 ? (kind <= 2 || both ? 2u : 1u) : 0u);
    if (size <= p || (kind < 3 && kind && count < 4)) {
        return false;
    }
    std::vector<double> values(count), knots(size + p + 1);
    input.read(reinterpret_cast<char*>(values.data()), count * sizeof(double));
    if (kind >= 9) {
        input.read(reinterpret_cast<char*>(knots.data()), knots.size() * sizeof(double));
    }
    std::vector<Point> points(weighted ? 0 : count + 2);
    std::vector<Pole>  poles(weighted ? count + 2 : 0);
    for (unsigned i = 0; i < count + 2; ++i) {
        std::array<double, 4> pt;
        if (!input.read(reinterpret_cast<char*>(pt.data()), sizeof(pt))) {
            return false;
        }
        if (weighted) {
            poles[i] = {pt[0], pt[1], pt[2], pt[3]};
        } else {
            points[i] = {pt[0], pt[1], pt[2]};
        }
    }
    using Clock     = std::chrono::steady_clock;
    const auto stop = [&](Clock::time_point start) {
        elapsed +=
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    };
#ifdef TS_REFERENCE_SMLIB
    static_cast<void>(checks);
    NL_STACKS memory{};
    N_InitNurbs(&memory);
    NL_CURVE curve{};
    N_CrvInitArrays(&curve);
    const auto                       k = NL_INDEX(count - 1);
    constexpr std::array<NL_FLAG, 3> modes{NL_UNIFORM, NL_CHORDLENGTH, NL_CENTRIPETAL};
    const auto                       spacing = modes[method];
    NL_KNOTVECTOR                    basis{NL_INDEX(knots.size() - 1), knots.data()};
    const auto                       start = Clock::now();
    NL_FLAG                          error;
    if (!kind) {
        error = N_FitCrvInterp(points.data(), k, p, spacing, &curve, &memory);
    } else if (kind <= 2) {
        auto fit = kind == 1 ? N_FitCrvDerivs : N_FitCrvTangents;
        error =
            fit(points.data(), k, p, points[count], points[count + 1], spacing, &curve, &memory);
    } else {
        const auto fit = [&](auto& data) {
            const auto type = weighted ? NL_HPOINT : NL_EPOINT;
            if (kind >= 9) {
                return N_FitCrvInterpGivenParams(
                    data.data(), k, type, values.data(), &basis, p, &curve, &memory);
            }
            if (both) {
                N_FitCalcKnotVectorEndDerivs(values.data(), k, p, &basis);
                return N_FitCrvKnotsAndDerivs(
                    data.data(),
                    k,
                    type,
                    values.data(),
                    &basis,
                    p,
                    &data[count],
                    &data[count + 1],
                    &curve,
                    &memory);
            }
            const auto side = initial ? NL_START : NL_END;
            if (N_FitCalcKnotVectorDeriv(values.data(), k, p, side, &basis)) {
                return NL_FLAG(NL_YES);
            }
            return N_FitCrvKnotsAndDeriv(
                data.data(),
                k,
                type,
                values.data(),
                &basis,
                p,
                &data[count + !initial],
                side,
                &curve,
                &memory);
        };
        error = weighted ? fit(poles) : fit(points);
    }
    stop(start);
    if (error) {
        output.put(0);
    } else {
        if (curve.pol->n + 1 != size || curve.knt->m + 1 != knots.size() || curve.p != p) {
            N_EndNurbs(&memory);
            return false;
        }
        Write(output, {curve.knt->U, knots.size()}, {curve.pol->Pw, size});
    }
    N_EndNurbs(&memory);
#else
    constexpr std::array modes{
        Parameterization::UNIFORM, Parameterization::CHORD_LENGTH, Parameterization::CENTRIPETAL};
    const auto spacing = modes[method];
    const auto start   = Clock::now();
    if (!kind) {
        const auto line = InterpolateLinear(std::span(points).first(count), spacing);
        stop(start);
        if (checks) {
            checks->put(bool(InterpolateCurve(std::span(points).first(count), 1, spacing)));
        }
        if (line) {
            Write(output, line->knots_, line->controls_);
        } else {
            output.put(0);
        }
        return bool(output);
    }
    std::optional<Curve> result;
    if (kind <= 2) {
        const auto fit = kind == 1 ? InterpolateWithDerivatives : InterpolateWithTangents;
        result = fit(std::span(points).first(count), points[count], points[count + 1], p, spacing);
    } else {
        const auto side = both ? CurveEnds::BOTH : initial ? CurveEnds::START : CurveEnds::END;
        const auto basis =
            kind >= 9 ? Basis::Adopt(p, std::move(knots)) : EndInterpolationBasis(values, p, side);
        if (basis) {
            const InterpolationAxis axis{*basis, values};
            const auto              fit = [&](const auto& data) {
                const auto samples = std::span(data).first(count);
                if (kind >= 9) {
                    return InterpolateCurveAt(samples, axis);
                }
                if (both) {
                    return InterpolateWithDerivativesAt(
                        samples, axis, data[count], data[count + 1]);
                }
                return InterpolateWithDerivativeAt(samples, axis, side, data[count + !initial]);
            };
            result = weighted ? fit(poles) : fit(points);
        }
    }
    stop(start);
    if (checks) {
        const auto accept = [&](const auto& data) {
            const auto samples = std::span(data).first(count);
            double     scale   = 1.;
            for (const auto& pt : samples) {
                for (int i = 0; i < pt.length(); ++i) {
                    scale = std::max(scale, std::abs(pt[i]));
                }
            }
            return result && IsInterpolationWithin(*result, values, samples, 1.e-9 * scale);
        };
        checks->put(weighted ? accept(poles) : accept(points));
    }
    if (result) {
        Write(output, result->Space().Knots(), result->Controls());
    } else {
        output.put(0);
    }
#endif
    return bool(output);
}
}

/**
 * @brief Replays binary fixtures without linking the two implementations together.
 * @param argc Number of arguments.
 * @param argv Executable, input and result paths.
 * @return Zero when every fixture was processed.
 */
int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        return 1;
    }
    std::ifstream                input(argv[1], std::ios::binary);
    std::ofstream                output(argv[2], std::ios::binary);
    std::array<std::uint32_t, 4> header;
    std::ofstream                checks;
    if (argc == 4) {
        checks.open(argv[3], std::ios::binary);
        if (!checks) {
            return 1;
        }
    }
    std::int64_t elapsed = 0;
    while (input.read(reinterpret_cast<char*>(header.data()), sizeof(header))) {
        if (!Replay(input, output, header, argc == 4 ? &checks : nullptr, elapsed)) {
            return 2;
        }
    }
    std::cout << elapsed << '\n';
    return input.eof() && !input.gcount() && output.flush() && (argc == 3 || checks.flush()) ? 0
                                                                                             : 3;
}

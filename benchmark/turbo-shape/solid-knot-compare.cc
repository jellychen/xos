/**
 * @file solid-knot-compare.cc
 * @brief Compares curve knot removal against an independently linked SMLib.
 */

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#else
#include <solid/curve/joints.h>
#include <solid/nurbs/basis-extrema.h>
#endif

namespace {
#ifdef TS_REFERENCE_SMLIB
using Pole = NL_CPOINT;
#else
using namespace XOS::TS::Solid;
using Pole = glm::dvec4;
#endif

/**
 * @brief Writes a curve in the native comparison format.
 * @param out Binary output.
 * @param degree Result degree or zero on failure.
 * @param knots Full output knots.
 * @param poles Output poles normalized to four components.
 */
void Write(
    std::ostream&           out,
    unsigned                degree,
    std::span<const double> knots = {},
    std::span<const Pole>   poles = {}) {
    const std::array<std::uint32_t, 4> header{degree, 0, std::uint32_t(knots.size()), 0};
    out.write(reinterpret_cast<const char*>(header.data()), sizeof(header));
    if (degree) {
        out.write(reinterpret_cast<const char*>(knots.data()), std::streamsize(knots.size_bytes()));
        for (auto h : poles) {
#ifdef TS_REFERENCE_SMLIB
            if (h.w == NL_NOW) {
                h.w = 1.;
            }
#endif
            const std::array values{h.x, h.y, h.z, h.w};
            out.write(reinterpret_cast<const char*>(values.data()), sizeof(values));
        }
    }
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Tries one native removal per copy at the original full interior breaks.
 * @param source Clamped input.
 * @param tolerance Per-call tolerance.
 * @param result Receives a copy edited in place.
 * @param memory Reference stack.
 * @return True on a failed reference call.
 */
bool Smooth(NL_CURVE& source, double tolerance, NL_CURVE& result, NL_STACKS& memory) {
    if (N_CrvCopy(&source, &result, &memory)) {
        return true;
    }
    const auto* u = source.knt->U;
    for (int i = source.p + 1; i <= source.pol->n;) {
        const int first = i++;
        while (i <= source.pol->n && u[first] == u[i]) {
            ++i;
        }
        if (i - first == source.p) {
            for (int pass = 0; pass < source.p; ++pass) {
                NL_INDEX removed = 0;
                if (N_CrvRemoveKnot(&result, u[first], 1, tolerance, &removed, &result, &memory)) {
                    return true;
                }
                if (!removed) {
                    break;
                }
            }
        }
    }
    return false;
}
#endif

/**
 * @brief Checks each basis directly, including those never selected by the removal sweep.
 * @param out Binary record stream.
 * @param knots Complete clamped vector.
 * @param degree Polynomial degree.
 * @return False on a write failure.
 */
bool Extrema(std::ostream& out, std::span<double> knots, unsigned degree) {
    const double tolerance = 1.e-5 * std::abs(knots.back() - knots.front());
    for (unsigned i = 0; i + degree + 1 < knots.size(); ++i) {
#ifdef TS_REFERENCE_SMLIB
        NL_KNOTVECTOR          space{NL_INDEX(knots.size() - 1), knots.data()};
        double                 t, peak;
        std::array<double, 17> low, high;
        if (N_BasisFindGlobalMax(&space, i, degree, tolerance, &peak, &t)) {
            peak = 1.;
        }
        const bool ok =
            !N_BasisFindAllSpanMaxima(&space, i, degree, tolerance, low.data(), high.data(), &t);
        if (!ok) {
            low.fill(0.);
            high.fill(1.);
        }
#else
        const double         peak = Detail::BasisMaximum(knots, i, degree, tolerance);
        Detail::BasisExtrema extrema;
        const bool           ok   = Detail::FindBasisExtrema(knots, i, degree, tolerance, extrema);
        const auto&          low  = extrema.low_;
        const auto&          high = extrema.high_;
#endif
        out.write(reinterpret_cast<const char*>(&peak), sizeof(peak));
        out.put(ok ? 1 : 0);
        const auto size = std::streamsize((degree + 1) * sizeof(double));
        out.write(reinterpret_cast<const char*>(low.data()), size);
        out.write(reinterpret_cast<const char*>(high.data()), size);
    }
    return bool(out);
}

/**
 * @brief Replays an error estimate, single edit, global edit, constrained edit or full joints.
 * @param input Binary input stream.
 * @param out Result stream.
 * @param elapsed Cumulative operation time in nanoseconds.
 * @param safety Optional local displacement and joint checks.
 * @return False for malformed input.
 */
bool Replay(std::istream& input, std::ostream& out, std::int64_t& elapsed, std::ostream* safety) {
    std::array<std::uint32_t, 5> header;
    double                       t, tolerance;
    if (!input.read(reinterpret_cast<char*>(header.data()), sizeof(header)) ||
        !input.read(reinterpret_cast<char*>(&t), sizeof(t)) ||
        !input.read(reinterpret_cast<char*>(&tolerance), sizeof(tolerance))) {
        return false;
    }
    const auto [p, m, mode, limit, count] = header;
    if (!p || p > 16 || m < 2 * p + 2 || m > 262144 || mode > 5 || limit > 32 || count > 128) {
        return false;
    }
    std::vector<double> knots(m);
    if (!input.read(reinterpret_cast<char*>(knots.data()), sizeof(double) * m)) {
        return false;
    }
    if (mode == 5) {
        return !count && !safety && Extrema(out, knots, p);
    }
    std::vector<Pole> poles(m - p - 1);
    for (auto& h : poles) {
        std::array<double, 4> values;
        if (!input.read(reinterpret_cast<char*>(values.data()), sizeof(values))) {
            return false;
        }
        h = {values[0], values[1], values[2], values[3]};
    }
#ifdef TS_REFERENCE_SMLIB
    if (safety) {
        return false;
    }
    std::vector<double>  parameters(count);
    std::vector<NL_FLAG> kinds(count);
#else
    std::vector<KnotConstraint> constraints(count);
#endif
    for (unsigned i = 0; i < count; ++i) {
        double        parameter;
        std::uint32_t kind;
        if (!input.read(reinterpret_cast<char*>(&parameter), sizeof(parameter)) ||
            !input.read(reinterpret_cast<char*>(&kind), sizeof(kind)) || kind < 1 || kind > 3) {
            return false;
        }
#ifdef TS_REFERENCE_SMLIB
        parameters[i] = parameter;
        kinds[i]      = kind;
#else
        constraints[i] = {parameter, static_cast<KnotConstraint::Kind>(kind)};
#endif
    }

    using Clock           = std::chrono::steady_clock;
    double        error   = -1.;
    std::uint32_t removed = 0;
#ifdef TS_REFERENCE_SMLIB
    if (std::ranges::all_of(poles, [](const Pole& h) { return h.w == 1.; })) {
        for (auto& h : poles) {
            h.w = NL_NOW;
        }
    }
    NL_STACKS memory{};
    N_InitNurbs(&memory);
    NL_KNOTVECTOR space{NL_INDEX(m - 1), knots.data()};
    NL_CPOLYGON   polygon{NL_INDEX(poles.size() - 1), poles.data()};
    NL_CURVE      source{&polygon, NL_DEGREE(p), &space}, result{};
    bool          failed = false;
    NL_INDEX      copies = 0;
    const auto    start  = Clock::now();
    if (!mode) {
        const auto [first, last] = std::equal_range(knots.begin(), knots.end(), t);
        if (first != last && first != knots.begin() && last != knots.end()) {
            failed = N_CrvRemoveKnotMaxErr(&source, last - knots.begin() - 1, last - first, &error);
        }
    } else if (mode == 1) {
        failed = N_CrvRemoveKnot(&source, t, limit, tolerance, &copies, &result, &memory);
    } else if (mode == 2) {
        failed = N_CrvRemoveKnots(&source, tolerance, &result, &memory);
    } else if (mode == 3) {
        failed = N_CrvRemoveKnotsParams(
            &source,
            parameters.data(),
            NL_INDEX(count) - 1,
            kinds.data(),
            tolerance,
            &result,
            &memory);
    } else {
        failed = Smooth(source, tolerance, result, memory);
    }
    elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    if (mode == 1 && !failed) {
        removed = copies;
    }
    if (!mode) {
        if (failed) {
            error = -1.;
        }
        out.write(reinterpret_cast<const char*>(&error), sizeof(error));
    } else {
        out.write(reinterpret_cast<const char*>(&removed), sizeof(removed));
        if (!failed) {
            Write(
                out,
                p,
                {result.knt->U, std::size_t(result.knt->m + 1)},
                {result.pol->Pw, std::size_t(result.pol->n + 1)});
        } else {
            Write(out, 0);
        }
    }
    N_EndNurbs(&memory);
#else
    auto basis = Basis::Adopt(p, std::move(knots));
    if (!basis) {
        return false;
    }
    const auto source = Curve::Adopt(std::move(*basis), std::move(poles));
    if (!source) {
        return false;
    }
    const auto           start = Clock::now();
    std::optional<Curve> result;
    if (!mode) {
        error = KnotRemovalError(*source, t).value_or(-1.);
    } else if (mode == 1) {
        result = RemoveKnot(*source, t, limit, tolerance, &removed);
    } else if (mode == 2) {
        result = RemoveKnots(*source, tolerance);
    } else if (mode == 3) {
        result = RemoveKnotsConstrained(*source, constraints, tolerance);
    } else {
        result = RemoveSmoothJoints(*source, tolerance);
    }
    elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    if (mode && safety) {
        safety->put(
            result && IsKnotRemovalWithin(*source, *result, tolerance, constraints) ? 1 : 0);
        if (mode == 4) {
            const auto edit = WithoutSmoothJoints(*source, tolerance);
            if (!edit) {
                return false;
            }
            safety->write(reinterpret_cast<const char*>(&edit->bound_), sizeof(double));
            Write(*safety, p, edit->curve_.Space().Knots(), edit->curve_.Controls());
        }
        if (!*safety) {
            return false;
        }
    }
    if (!mode) {
        out.write(reinterpret_cast<const char*>(&error), sizeof(error));
    } else {
        out.write(reinterpret_cast<const char*>(&removed), sizeof(removed));
        if (result) {
            Write(out, p, result->Space().Knots(), result->Controls());
        } else {
            Write(out, 0);
        }
    }
#endif
    return bool(out);
}
}

/**
 * @brief Compares complete removal records without timing parsing or serialization.
 * @param argc Argument count including executable.
 * @param argv Input, output and optional local verification paths.
 * @return Zero on a complete replay.
 */
int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary);
    std::ofstream output(argv[2], std::ios::binary);
    if (!input || !output) {
        return 2;
    }
    std::ofstream safety;
    if (argc == 4) {
        safety.open(argv[3], std::ios::binary);
        if (!safety) {
            return 2;
        }
    }
    std::int64_t elapsed = 0;
    while (input.peek() != std::char_traits<char>::eof()) {
        if (!Replay(input, output, elapsed, argc == 4 ? &safety : nullptr)) {
            return 1;
        }
    }
    std::cout << elapsed << '\n';
    return input.eof() && output.flush() && (argc == 3 || safety.flush()) ? 0 : 1;
}

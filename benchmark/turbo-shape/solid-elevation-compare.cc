/**
 * @file solid-elevation-compare.cc
 * @brief Replays degree changes against a separately compiled SMLib.
 */

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#else
#include <solid/curve/joints.h>
#include <solid/surface/surface.h>
#endif

namespace {

#ifdef TS_REFERENCE_SMLIB
using Pole = NL_CPOINT;
#else
using namespace XOS::TS::Solid;
using Pole = glm::dvec4;
#endif

/**
 * @brief Writes clamped knots and U-fast projective controls with explicit dimensions.
 * @param output Binary result stream.
 * @param p U degree or zero on failure.
 * @param q V degree or zero for curves.
 * @param u U knot vector.
 * @param v V knot vector.
 * @param at Control accessor with U and V indices.
 */
template <class Access>
void Write(
    std::ostream&           output,
    unsigned                p,
    unsigned                q,
    std::span<const double> u,
    std::span<const double> v,
    const Access&           at) {
    const std::array<std::uint32_t, 4> shape{
        p, q, std::uint32_t(u.size()), std::uint32_t(v.size())};
    output.write(reinterpret_cast<const char*>(shape.data()), sizeof(shape));
    if (!p) {
        return;
    }
    for (auto knots : {u, v}) {
        if (!knots.empty()) {
            output.write(
                reinterpret_cast<const char*>(knots.data()), std::streamsize(knots.size_bytes()));
        }
    }
    for (std::size_t j = 0; j < (q ? v.size() - q - 1 : 1); ++j) {
        for (std::size_t i = 0; i < u.size() - p - 1; ++i) {
            const auto& h = at(i, j);
#ifdef TS_REFERENCE_SMLIB
            const auto z      = h.z == NL_NOZ ? 0. : h.z;
            const auto weight = h.w == NL_NOW ? 1. : h.w;
#else
            const auto z      = h.z;
            const auto weight = h.w;
#endif
            const std::array record{h.x, h.y, z, weight};
            output.write(reinterpret_cast<const char*>(record.data()), sizeof(record));
        }
    }
}

/**
 * @brief Runs one edit, excluding input preparation and serialization from the timer.
 * @param input Binary fixtures.
 * @param output Complete result nets and knots.
 * @param elapsed Sum of operation times in nanoseconds.
 * @param checked Require the kernel to certify a displacement limit.
 * @param reduce Read reduction mode and tolerance instead of a target degree.
 * @param removal Read a tensor knot query or edit instead of a degree change.
 * @return False for an invalid or truncated fixture.
 */
bool Replay(
    std::istream& input,
    std::ostream& output,
    std::int64_t& elapsed,
    bool          checked,
    bool          reduce,
    bool          removal) {
    std::array<std::uint32_t, 6> header;
    if (!input.read(reinterpret_cast<char*>(header.data()), sizeof(header))) {
        return false;
    }
    const auto [p, q, nu, nv, axis, degree] = header;
    if (!p || p > 16 || q > 16 || axis > (removal && degree == 2 ? 2u : 1u) ||
        (!q && (axis || nv)) ||
        (removal  ? (!q || degree > 2)
         : reduce ? (degree > (q ? 1u : 2u))
                  : degree < (axis ? q : p)) ||
        degree > 16 || nu < 2 * p + 2 || (q && nv < 2 * q + 2) || nu > 4096 || nv > 4096) {
        return false;
    }
    double        tolerance = 0.;
    double        parameter = 0.;
    std::uint32_t copies    = 0;
    if (removal && (!input.read(reinterpret_cast<char*>(&parameter), sizeof(parameter)) ||
                    !input.read(reinterpret_cast<char*>(&copies), sizeof(copies)) || copies > 32)) {
        return false;
    }
    if ((reduce || removal) &&
        !input.read(reinterpret_cast<char*>(&tolerance), sizeof(tolerance))) {
        return false;
    }
    const auto width = nu - p - 1, height = q ? nv - q - 1 : 1;
    if (width * height > 1048576) {
        return false;
    }
    std::vector<double> u(nu), v(nv);
    for (auto* knots : {&u, &v}) {
        if (!knots->empty() && !input.read(
                                   reinterpret_cast<char*>(knots->data()),
                                   std::streamsize(knots->size() * sizeof(double)))) {
            return false;
        }
    }
    std::vector<Pole> controls(width * height);
    for (unsigned j = 0; j < height; ++j) {
        for (unsigned i = 0; i < width; ++i) {
            std::array<double, 4> h;
            if (!input.read(reinterpret_cast<char*>(h.data()), sizeof(h))) {
                return false;
            }
#ifdef TS_REFERENCE_SMLIB
            const auto index = i * height + j;
#else
            const auto index = j * width + i;
#endif
            controls[index] = {h[0], h[1], h[2], h[3]};
        }
    }
    const auto empty = [&] {
        Write(output, 0, 0, {}, {}, [](std::size_t, std::size_t) { return Pole{}; });
    };
    using Clock     = std::chrono::steady_clock;
    const auto stop = [&](Clock::time_point start) {
        elapsed +=
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    };
#ifdef TS_REFERENCE_SMLIB
    if (checked) {
        return false;
    }
    if (std::ranges::all_of(controls, [](const Pole& h) { return h.w == 1.; })) {
        for (auto& h : controls) {
            h.w = NL_NOW;
        }
    }
    NL_STACKS memory{};
    N_InitNurbs(&memory);
    NL_KNOTVECTOR ku{NL_INDEX(nu - 1), u.data()};
    if (!q) {
        NL_CPOLYGON polygon{NL_INDEX(width - 1), controls.data()};
        NL_CURVE    source{&polygon, NL_DEGREE(p), &ku}, result{};
        if (reduce && degree == 2) {
            for (auto& h : controls) {
                h.z = NL_NOZ;
            }
        }
        NL_FLAG    accepted = NL_YES;
        double     error    = 0.;
        const auto start    = Clock::now();
        bool       failed;
        if (!reduce) {
            failed = N_CrvElevateDegree(&source, degree - p, &result, nullptr, &memory);
        } else if (degree == 1) {
            failed = N_CrvReduceDegree(&source, tolerance, &result, nullptr, &memory);
        } else {
            failed = N_CrvReduceDegreeOnce(
                &source, tolerance, &accepted, &result, &error, nullptr, &memory);
        }
        stop(start);
        if (reduce && !checked && degree == 0) {
            output.write(reinterpret_cast<const char*>(&error), sizeof(error));
        }
        if (failed || !accepted) {
            empty();
        } else {
            Write(
                output,
                result.p,
                0,
                {result.knt->U, std::size_t(result.knt->m + 1)},
                {},
                [&](std::size_t i, std::size_t) { return result.pol->Pw[i]; });
        }
    } else {
        std::vector<Pole*> rows(width);
        for (unsigned i = 0; i < width; ++i) {
            rows[i] = controls.data() + i * height;
        }
        NL_CNET       net{NL_INDEX(width - 1), NL_INDEX(height - 1), rows.data()};
        NL_KNOTVECTOR kv{NL_INDEX(nv - 1), v.data()};
        NL_SURFACE    source{&net, NL_DEGREE(p), NL_DEGREE(q), &ku, &kv}, result{};
        const auto    direction = axis == 2 ? NL_UVDIR : axis ? NL_VDIR : NL_UDIR;
        NL_INDEX      removed   = 0;
        const auto    start     = Clock::now();
        if (removal && !degree) {
            const auto& knots        = axis ? v : u;
            const auto [first, last] = std::equal_range(knots.begin(), knots.end(), parameter);
            double error             = std::numeric_limits<double>::max();
            if (first == last || first == knots.begin() || last == knots.end() ||
                N_SrfRemoveOneKnot(
                    &source,
                    last - knots.begin() - 1,
                    last - first,
                    0,
                    (axis ? width : height) - 1,
                    direction,
                    &error)) {
                error = -1.;
            }
            stop(start);
            output.write(reinterpret_cast<const char*>(&error), sizeof(error));
            N_EndNurbs(&memory);
            return bool(output);
        }
        NL_FLAG    accepted = NL_YES;
        double     residual = 0.;
        const bool failed =
            reduce ? (degree ? N_SrfReduceDegreeToTol(&source, tolerance, &result, nullptr, &memory)
                             : N_SrfReduceDegree(
                                   &source,
                                   tolerance,
                                   direction,
                                   &accepted,
                                   &result,
                                   &residual,
                                   nullptr,
                                   &memory))
            : !removal ? N_SrfElevateDegree(
                             &source, degree - (axis ? q : p), direction, &result, nullptr, &memory)
            : degree == 1
                ? N_SrfRemoveKnotConditional(
                      &source, parameter, copies, tolerance, direction, &removed, &result, &memory)
                : N_SrfRemoveAllKnots(&source, tolerance, direction, &result, &memory);
        stop(start);
        if (removal) {
            const std::uint32_t count = failed ? 0 : removed;
            output.write(reinterpret_cast<const char*>(&count), sizeof(count));
        }
        if (reduce && !degree) {
            output.write(reinterpret_cast<const char*>(&residual), sizeof(residual));
        }
        if (failed || !accepted) {
            empty();
        } else {
            Write(
                output,
                result.p,
                result.q,
                {result.knu->U, std::size_t(result.knu->m + 1)},
                {result.knv->U, std::size_t(result.knv->m + 1)},
                [&](std::size_t i, std::size_t j) { return result.net->Pw[i][j]; });
        }
    }
    N_EndNurbs(&memory);
#else
    auto a = Basis::Adopt(p, std::move(u));
    if (!a) {
        return false;
    }
    if (reduce && degree == 2) {
        std::vector<glm::dvec2> uv;
        uv.reserve(controls.size());
        for (const auto& h : controls) {
            uv.emplace_back(h);
        }
        const auto source = UVSpline::Create(a->Knots(), uv);
        if (!source) {
            return false;
        }
        const auto start  = Clock::now();
        const auto result = DegreeReduced(*source);
        stop(start);
        if (result) {
            Write(
                output,
                result->Space().Degree(),
                0,
                result->Space().Knots(),
                {},
                [&](std::size_t i, std::size_t) {
                    return Pole(glm::dvec2(result->Controls()[i]), 0., 1.);
                });
        } else {
            empty();
        }
    } else if (!q) {
        const auto source = Curve::Adopt(std::move(*a), std::move(controls));
        if (!source) {
            return false;
        }
        double     error  = 0.;
        const auto start  = Clock::now();
        const auto result = [&] {
            if (reduce) {
                if (checked) {
                    return degree == 1 ? ReduceDegreeChecked(*source, tolerance)
                                       : ReduceDegreeOnceChecked(*source, tolerance);
                }
                return degree == 1 ? ReduceDegree(*source, tolerance)
                                   : ReduceDegreeOnce(*source, tolerance, &error);
            }
            return checked ? ElevateDegreeChecked(*source, degree, 1.e-10)
                           : ElevateDegree(*source, degree);
        }();
        stop(start);
        if (reduce && !checked && degree == 0) {
            output.write(reinterpret_cast<const char*>(&error), sizeof(error));
        }
        if (!result) {
            empty();
        } else {
            Write(
                output,
                result->Space().Degree(),
                0,
                result->Space().Knots(),
                {},
                [&](std::size_t i, std::size_t) { return result->Controls()[i]; });
        }
    } else {
        auto b = Basis::Adopt(q, std::move(v));
        if (!b) {
            return false;
        }
        const auto source = Surface::Nurbs(Tensor{
            {std::move(*a), std::move(*b)},
            std::move(controls)
        });
        if (!source) {
            return false;
        }
        unsigned   removed = 0;
        const auto start   = Clock::now();
        if (removal && !degree) {
            const double error = source.KnotRemovalError(axis, parameter).value_or(-1.);
            stop(start);
            output.write(reinterpret_cast<const char*>(&error), sizeof(error));
            return bool(output);
        }
        double     residual = 0.;
        const auto result =
            reduce ? (checked ? (degree ? source.ReduceDegreeChecked(tolerance)
                                        : source.ReduceDegreeOnceChecked(axis, tolerance))
                              : (degree ? source.ReduceDegree(tolerance)
                                        : source.ReduceDegreeOnce(axis, tolerance, &residual)))
            : removal
                ? (degree == 1 ? source.RemoveKnot(axis, parameter, copies, tolerance, &removed)
                               : source.RemoveKnots(tolerance, axis))
            : checked ? source.ElevateDegreeChecked(axis, degree, 1.e-10)
                      : source.ElevateDegree(axis, degree);
        stop(start);
        if (reduce && !degree && !checked) {
            output.write(reinterpret_cast<const char*>(&residual), sizeof(residual));
        }
        if (removal) {
            output.write(reinterpret_cast<const char*>(&removed), sizeof(removed));
            if (checked) {
                output.put(result && source.IsKnotRemovalWithin(result, tolerance) ? 1 : 0);
            }
        }
        if (const auto* net = result.ControlNet()) {
            const auto& [s, t] = net->basis_;
            Write(
                output,
                s.Degree(),
                t.Degree(),
                s.Knots(),
                t.Knots(),
                [&](std::size_t i, std::size_t j) { return net->controls_[j * s.Count() + i]; });
        } else {
            empty();
        }
    }
#endif
    return bool(output);
}

}

/**
 * @brief Streams fixtures and prints the total measured kernel time in nanoseconds.
 * @param argc Argument count.
 * @param argv Input and output paths and optional degree or tensor removal mode.
 * @return Zero on complete replay.
 */
int main(int argc, char** argv) {
    const auto option = argc == 4 ? std::string_view(argv[3]) : std::string_view{};
    const bool checked =
        option == "--remove-checked" || option == "--checked" || option == "--reduce-checked";
    const bool reduce  = option == "--reduce" || option == "--reduce-checked";
    const bool removal = option == "--remove" || option == "--remove-checked";
    if (argc != 3 && !checked && !reduce && !removal) {
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary);
    std::ofstream output(argv[2], std::ios::binary);
    if (!input || !output) {
        return 2;
    }
    std::int64_t elapsed = 0;
    while (input.peek() != std::char_traits<char>::eof()) {
        if (!Replay(input, output, elapsed, checked, reduce, removal)) {
            return 1;
        }
    }
    std::cout << elapsed << '\n';
    return input.eof() && output.flush() ? 0 : 1;
}

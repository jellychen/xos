/**
 * @file solid-interpolation-compare.cc
 * @brief Replays global interpolation with either the kernel or a separately linked SMLib.
 */

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <string_view>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#else
#include <solid/nurbs/band-lu.h>
#include <solid/nurbs/interpolate.h>
#include <solid/nurbs/linear-fit.h>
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
 * @brief Replays raw LU factors or division guards without the public solve adapter.
 * @return Zero on complete input and successful output.
 */
int CheckFactors() {
    std::array<std::uint32_t, 2> shape;
    while (std::cin.peek() != std::char_traits<char>::eof()) {
        if (!std::cin.read(reinterpret_cast<char*>(shape.data()), sizeof(shape))) {
            return 1;
        }
        const auto [n, band] = shape;
        if (n > 4096 || band > 256) {
            return 1;
        }
        if (!n) {
            std::array<double, 2> pair;
            if (!std::cin.read(reinterpret_cast<char*>(pair.data()), sizeof(pair))) {
                return 1;
            }
#ifdef TS_REFERENCE_SMLIB
            std::cout.put(char(!N_FloatOpIsBad(pair[0], pair[1], NL_DIVISION)));
#else
            std::cout.put(char(Detail::SafeQuotient(pair[0], pair[1])));
#endif
            continue;
        }
        const auto          width = 2 * band + 1;
        std::vector<double> values(n * width);
        const auto          bytes  = std::streamsize(values.size() * sizeof(double));
        auto*               buffer = reinterpret_cast<char*>(values.data());
        if (!std::cin.read(buffer, bytes)) {
            return 1;
        }
#ifdef TS_REFERENCE_SMLIB
        std::vector<double*> rows(n);
        for (unsigned i = 0; i < n; ++i) {
            rows[i] = values.data() + i * width;
        }
        NL_RMATRIX matrix{};
        N_CreateRealMatrix(&matrix, n - 1, n - 1, rows.data(), NL_MT_BANDED, width);
        const bool result = !N_RealMatrixLuDecompose(&matrix);
#else
        const bool result = Detail::FactorBand(values, band);
#endif
        std::cout.put(char(result));
        std::cout.write(buffer, bytes);
    }
    return std::cin.eof() && std::cout.flush() ? 0 : 1;
}

/**
 * @brief Reads or generates the abscissae and records a single curve or tensor net.
 * @param input Binary fixtures.
 * @param output Binary results in U-fast order.
 * @param header Dimensions, degrees, input type and parameterization.
 * @param elapsed Total kernel time in nanoseconds.
 * @return False on malformed or truncated data.
 */
bool Replay(
    std::istream&                       input,
    std::ostream&                       output,
    const std::array<std::uint32_t, 6>& header,
    std::int64_t&                       elapsed) {
    const auto [width, height, p, q, kind, method] = header;
    if (!p || p > 16 || p >= width || !height || q > 16 || q >= height || (!q && height != 1) ||
        kind > 3 || method > 2 || width > 4096 || height > 4096 || width * height > 1048576) {
        return false;
    }
    const bool          grid  = height > 1;
    const auto          count = width * height;
    std::vector<double> u(width), v(grid ? height : 0), ku(width + p + 1),
        kv(grid ? height + q + 1 : 0);
    const auto read = [&](std::vector<double>& values) {
        input.read(
            reinterpret_cast<char*>(values.data()),
            std::streamsize(values.size() * sizeof(double)));
    };
    if (kind == 1 || kind == 2) {
        read(u);
        read(ku);
        if (grid) {
            read(v);
            read(kv);
        }
    }
    std::vector<Point> points;
    std::vector<Pole>  weighted;
    if (kind >= 2) {
        weighted.resize(count);
    } else {
        points.resize(count);
    }
    for (unsigned j = 0; j < height; ++j) {
        for (unsigned i = 0; i < width; ++i) {
            std::array<double, 4> row;
            input.read(reinterpret_cast<char*>(row.data()), sizeof(row));
            if (!input) {
                return false;
            }
#ifdef TS_REFERENCE_SMLIB
            const auto index = i * height + j;
#else
            const auto index = j * width + i;
#endif
            if (kind >= 2) {
                weighted[index] = {row[0], row[1], row[2], row[3]};
            } else {
                points[index] = {row[0], row[1], row[2]};
            }
        }
    }
    const auto write = [&](std::span<const double> values) {
        if (!values.empty()) {
            output.write(
                reinterpret_cast<const char*>(values.data()), std::streamsize(values.size_bytes()));
        }
    };
    const auto status = [&](bool spaced, bool solved) {
        output.put(char(spaced));
        output.put(char(solved));
        if (spaced) {
            write(u);
            write(v);
        }
    };
    using Clock = std::chrono::steady_clock;
#ifdef TS_REFERENCE_SMLIB
    NL_STACKS memory{};
    N_InitNurbs(&memory);
    NL_CURVE   curve{};
    NL_SURFACE surface{};
    N_CrvInitArrays(&curve);
    N_SrfInitArrays(&surface);
    std::vector<void*> rows(width);
    for (unsigned i = 0; i < width; ++i) {
        rows[i] = kind >= 2 ? static_cast<void*>(weighted.data() + i * height)
                            : static_cast<void*>(points.data() + i * height);
    }
    const auto                       n = NL_INDEX(width - 1), m = NL_INDEX(height - 1);
    constexpr std::array<NL_FLAG, 3> modes{NL_UNIFORM, NL_CHORDLENGTH, NL_CENTRIPETAL};
    const auto                       mode = modes[method];
    NL_KNOTVECTOR a{NL_INDEX(ku.size() - 1), ku.data()}, b{NL_INDEX(kv.size()) - 1, kv.data()};
    const auto    type = kind >= 2 ? NL_HPOINT : NL_EPOINT;
    if (kind == 3) {
        const bool valid =
            grid ? !N_FitCalcSrfParamValues(rows.data(), n, m, type, mode, u.data(), v.data())
                 : !N_FitCalcCrvParamValues(weighted.data(), n, type, mode, u.data());
        status(valid, false);
        N_EndNurbs(&memory);
        return bool(output);
    }
    const bool spaced =
        kind ||
        (grid ? !N_FitCalcSrfParamValues(rows.data(), n, m, NL_EPOINT, mode, u.data(), v.data())
              : !N_FitCalcCrvParamValues(points.data(), n, NL_EPOINT, mode, u.data()));
    const auto begin = Clock::now();
    const bool solved =
        grid
            ? (kind ? !N_FitSrfToPtsKnots(
                          rows.data(),
                          n,
                          m,
                          type,
                          u.data(),
                          v.data(),
                          &a,
                          &b,
                          p,
                          q,
                          &surface,
                          &memory)
                    : !N_FitSrfToPts(
                          reinterpret_cast<NL_POINT**>(rows.data()),
                          n,
                          m,
                          p,
                          q,
                          mode,
                          &surface,
                          &memory))
            : (kind ? !N_FitCrvInterpGivenParams(rows[0], n, type, u.data(), &a, p, &curve, &memory)
                    : !N_FitCrvInterp(points.data(), n, p, mode, &curve, &memory));
    elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count();
    status(spaced, solved);
    if (solved) {
        double *    s = nullptr, *t = nullptr;
        NL_CPOINT*  line = nullptr;
        NL_CPOINT** net  = nullptr;
        if (grid) {
            N_SrfGetCPtsAndKnots(&surface, &net, &s, &t);
        } else {
            N_CrvGetCPtsAndKnots(&curve, &line, &s);
        }
        write({s, ku.size()});
        if (grid) {
            write({t, kv.size()});
        }
        for (unsigned j = 0; j < height; ++j) {
            for (unsigned i = 0; i < width; ++i) {
                const auto& h = grid ? net[i][j] : line[i];
                write(std::array{h.x, h.y, h.z, h.w == NL_NOW ? 1. : h.w});
            }
        }
    }
    if (!grid && !kind && p == 1 && spaced) {
        if (!solved) {
            return false;
        }
        double*    s    = nullptr;
        NL_CPOINT* line = nullptr;
        N_CrvGetCPtsAndKnots(&curve, &line, &s);
        write({s, ku.size()});
        for (unsigned i = 0; i < width; ++i) {
            const auto& h = line[i];
            write(std::array{h.x, h.y, h.z, h.w == NL_NOW ? 1. : h.w});
        }
    }
    N_EndNurbs(&memory);
#else
    constexpr std::array modes{
        Parameterization::UNIFORM, Parameterization::CHORD_LENGTH, Parameterization::CENTRIPETAL};
    const auto mode = modes[method];
    if (kind == 3) {
        if (grid) {
            auto values = SurfaceParameters(weighted, width, height, mode);
            if (values) {
                u = std::move((*values)[0]);
                v = std::move((*values)[1]);
            }
            status(bool(values), false);
        } else {
            auto values = CurveParameters(weighted, mode);
            if (values) {
                u = std::move(*values);
            }
            status(bool(values), false);
        }
        return bool(output);
    }
    bool spaced = true;
    if (!kind && grid) {
        const auto parameters = SurfaceParameters(points, width, height, mode);
        spaced                = bool(parameters);
        if (spaced) {
            u = (*parameters)[0];
            v = (*parameters)[1];
        }
    } else if (!kind) {
        auto parameters = CurveParameters(points, mode);
        spaced          = bool(parameters);
        if (spaced) {
            u = std::move(*parameters);
        }
    }
    const auto a = kind ? Basis::Create(p, ku) : std::nullopt,
               b = kind && grid ? Basis::Create(q, kv) : std::nullopt;
    if (kind && (!a || (grid && !b))) {
        return false;
    }
    const auto           begin = Clock::now();
    std::optional<Curve> curve;
    Surface              surface;
    if (grid) {
        surface = !kind       ? InterpolateSurface(points, width, height, p, q, mode)
                  : kind == 1 ? InterpolateSurfaceAt(points, {*a, u}, {*b, v})
                              : InterpolateSurfaceAt(weighted, {*a, u}, {*b, v});
    } else {
        curve = !kind       ? InterpolateCurve(points, p, mode)
                : kind == 1 ? InterpolateCurveAt(points, {*a, u})
                            : InterpolateCurveAt(weighted, {*a, u});
    }
    elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count();
    const auto* net = surface.ControlNet();
    status(spaced, net || curve);
    if (net || curve) {
        if (net) {
            write(net->basis_[0].Knots());
            write(net->basis_[1].Knots());
        } else {
            write(curve->Space().Knots());
        }
        const auto poles = net ? std::span(net->controls_) : curve->Controls();
        for (const auto& h : poles) {
            write(std::array{h.x, h.y, h.z, h.w});
        }
    }
    if (!grid && !kind && p == 1 && spaced) {
        const auto fit = Detail::FitLinear(points, u);
        write(fit.knots_);
        for (const auto& h : fit.controls_) {
            write(std::array{h.x, h.y, h.z, h.w});
        }
    }
#endif
    return bool(output);
}
}

/**
 * @brief Runs the same byte stream in the two independent executables.
 * @param argc Argument count.
 * @param argv Fixture and result paths.
 * @return Nonzero on a stream failure.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--factors") {
        return CheckFactors();
    }
    if (argc != 3) {
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary);
    std::ofstream output(argv[2], std::ios::binary);
    if (!input || !output) {
        return 2;
    }
    std::int64_t                 elapsed = 0;
    std::array<std::uint32_t, 6> header;
    while (input.peek() != std::char_traits<char>::eof()) {
        if (!input.read(reinterpret_cast<char*>(header.data()), sizeof(header)) ||
            !Replay(input, output, header, elapsed)) {
            return 1;
        }
    }
    std::cout << elapsed << '\n';
    return input.eof() && output.flush() ? 0 : 1;
}

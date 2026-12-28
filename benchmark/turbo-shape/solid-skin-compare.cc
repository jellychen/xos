/**
 * @file solid-skin-compare.cc
 * @brief Serializes the complete loft tensor in original UV order for two
 * independent builds.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmBSplineCurve.h>
#include <SmBSplineSurface.h>
#else
#include <solid/construct/loft.h>
#endif

#include <array>
#include <bit>
#include <chrono>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Pole  = std::array<double, 4>;

/**
 * @brief Reads a binary64 value encoded as a decimal unsigned integer.
 * @return Decoded value.
 * @throws std::runtime_error If the fixture is incomplete.
 */
double Read() {
    std::uint64_t bits;
    if (!(std::cin >> bits)) {
        throw std::runtime_error("Truncated skin input");
    }
    return std::bit_cast<double>(bits);
}

/**
 * @brief Preserves signed zero and every bit of the coordinate.
 * @param value Component to write after the status.
 */
void Write(double value) {
    std::cout << ' ' << std::bit_cast<std::uint64_t>(value);
}

/**
 * @brief Outputs construction time without fixture creation or control net inspection.
 * @param start Start of the surface call.
 * @param success Whether a surface was produced.
 */
void Duration(Clock::time_point start, bool success) {
    const auto elapsed = Clock::now() - start;
    std::cout << success << ' '
              << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
}

/**
 * @brief Replays the identical expanded knots and Euclidean controls in either kernel.
 * @param degree Requested degree across sections.
 * @param count Number of input curves.
 * @param acrossU Whether section indices run in U.
 * @param compatible Caller guarantees matching curve bases.
 * @param timing Report the duration alone after the status.
 * @throws std::runtime_error If a fixture or a returned tensor is incomplete.
 */
void Compare(unsigned degree, unsigned count, bool acrossU, bool compatible, bool timing) {
#ifdef TS_REFERENCE_SMLIB
    SmContext                                    context;
    SmTArray<SmBSplineCurve*>                    sections;
    std::vector<std::unique_ptr<SmBSplineCurve>> curves;
#else
    using namespace XOS::TS::Solid;
    std::vector<Curve> sections;
#endif
    for (unsigned j = 0; j < count; ++j) {
        unsigned d, n;
        if (!(std::cin >> d >> n) || !d || d > 16 || n <= d || n > 4096) {
            throw std::runtime_error("Bad section size");
        }
        std::vector<double> expanded(n + d + 1);
        for (auto& t : expanded) {
            t = Read();
        }
        std::vector<Pole> input(n);
        for (auto& p : input) {
            for (auto& x : p) {
                x = Read();
            }
        }
#ifdef TS_REFERENCE_SMLIB
        SmTArray<SmPoint3d> points;
        SmTArray<double>    weights, knots;
        SmTArray<ULONG>     mult;
        for (const auto& p : input) {
            points.Add(SmPoint3d(p[0], p[1], p[2]));
            weights.Add(p[3]);
        }
        for (unsigned i = 0; i < expanded.size();) {
            auto first = i++;
            while (i < expanded.size() && expanded[i] == expanded[first]) {
                ++i;
            }
            knots.Add(expanded[first]);
            mult.Add(i - first);
        }
        SmBSplineCurve* raw = nullptr;
        if (SmBSplineCurve::CreateCanonical(
                context,
                3,
                d,
                points,
                SM_CF_UNSPECIFIED,
                mult,
                knots,
                SM_KT_UNSPECIFIED,
                &weights,
                nullptr,
                raw) != SM_SUCCESS ||
            !raw) {
            throw std::runtime_error("Reference generator rejected");
        }
        curves.emplace_back(raw);
        sections.Add(raw);
#else
        std::vector<glm::dvec4> poles;
        for (const auto& p : input) {
            poles.emplace_back(p[0], p[1], p[2], p[3]);
        }
        sections.push_back(
            Curve::FromEuclidean(Basis::Adopt(d, std::move(expanded)).value(), std::move(poles))
                .value());
#endif
    }
#ifdef TS_REFERENCE_SMLIB
    SmBSplineSurface* surface = nullptr;
    SmBSplineSurface* ends[2] = {};
    const auto        start   = Clock::now();
    const auto        status  = SmBSplineSurface::CreateSkinnedSurface(
        context,
        sections,
        compatible,
        acrossU ? SM_SP_U : SM_SP_V,
        0.,
        nullptr,
        nullptr,
        FALSE,
        nullptr,
        ends,
        surface,
        degree);
    const bool success = status == SM_SUCCESS && surface;
    if (timing) {
        Duration(start, success);
    }
    std::unique_ptr<SmBSplineSurface> owner(surface);
    if (timing) {
        return;
    }
    std::cout << success;
    if (!success) {
        return;
    }
    for (auto dir : {SM_SP_U, SM_SP_V}) {
        SmTArray<double> values;
        SmTArray<ULONG>  repeats;
        if (surface->GetKnots(dir, values, &repeats) != SM_SUCCESS) {
            throw std::runtime_error("Missing skin knots");
        }
        std::cout << ' ' << surface->GetDegree(dir) << ' ' << surface->GetNumberControlPoints(dir);
        for (ULONG i = 0; i < values.GetSize(); ++i) {
            for (ULONG k = 0; k < repeats[i]; ++k) {
                Write(values[i]);
            }
        }
    }
    for (ULONG v = 0; v < surface->GetNumberControlPoints(SM_SP_V); ++v) {
        for (ULONG u = 0; u < surface->GetNumberControlPoints(SM_SP_U); ++u) {
            SmPoint3d p;
            double    w;
            if (surface->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, u, v, p, w) != SM_SUCCESS) {
                throw std::runtime_error("Missing skin control");
            }
            Write(p.x);
            Write(p.y);
            Write(p.z);
            Write(w);
        }
    }
#else
    const auto start = Clock::now();
    const auto surface =
        compatible ? LoftSurface(sections, degree) : Surface::SkinNurbs(sections, degree, acrossU);
    if (timing) {
        Duration(start, bool(surface));
        return;
    }
    std::cout << bool(surface);
    if (!surface) {
        return;
    }
    const auto& net = *surface.ControlNet();
    for (const auto& basis : net.basis_) {
        std::cout << ' ' << basis.Degree() << ' ' << basis.Count();
        for (const double t : basis.Knots()) {
            Write(t);
        }
    }
    for (auto p : net.controls_) {
        for (unsigned i = 0; i < 4; ++i) {
            Write(p[i]);
        }
    }
#endif
}
}

/**
 * @brief Replays rows until end of file, rejecting oversized or truncated input.
 * @param argc Argument count.
 * @param argv Optional --compatible followed by an optional --time.
 * @return Zero for complete input.
 */
int main(int argc, char** argv) {
    const bool compatible = argc >= 2 && std::string_view(argv[1]) == "--compatible";
    const bool timing     = argc >= 2 && std::string_view(argv[argc - 1]) == "--time";
    if (argc != 1 + int(timing) + int(compatible)) {
        return 1;
    }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    unsigned degree, count, axis;
    while (std::cin >> std::ws && !std::cin.eof()) {
        if (!(std::cin >> degree >> count >> axis) || !degree || degree > 3 || count < 2 ||
            count > 4096 || axis > 1 || (compatible && axis)) {
            return 1;
        }
        Compare(degree, count, axis, compatible, timing);
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

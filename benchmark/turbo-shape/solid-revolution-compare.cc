/**
 * @file solid-revolution-compare.cc
 * @brief Serializes the complete rotation or translation tensor in original UV order for two
 * independent builds.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmBSplineCurve.h>
#include <SmBSplineSurface.h>
#else
#include <solid/surface/surface.h>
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
        throw std::runtime_error("Truncated sweep input");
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
 * @brief Creates one clamped generator with an optional internal knot.
 * @param degree Profile degree.
 * @param count Number of generator poles.
 * @param translate Read a trajectory instead of a rotation axis.
 * @param timing Emit time in place of the tensor.
 * @throws std::runtime_error When either library cannot read the fixture or return a complete net.
 */
void Compare(unsigned degree, unsigned count, bool translate, bool timing) {
    bool                  swap  = false;
    double                angle = 0.;
    std::array<double, 3> origin{}, axis{};
    unsigned              pathDegree = 0, pathCount = 0;
    if (translate) {
        if (!(std::cin >> pathDegree >> pathCount) || !pathDegree || pathDegree > 16 ||
            pathCount < pathDegree + 1 || pathCount > 2 * pathDegree + 1) {
            throw std::runtime_error("Bad trajectory");
        }
    } else {
        swap   = Read() != 0.;
        angle  = Read();
        origin = {Read(), Read(), Read()};
        axis   = {Read(), Read(), Read()};
    }
    const auto read = [](unsigned n) {
        std::vector<Pole> input(n);
        for (auto& p : input) {
            for (auto& value : p) {
                value = Read();
            }
        }
        return input;
    };
    const auto profile = read(count), trajectory = read(pathCount);
#ifdef TS_REFERENCE_SMLIB
    SmContext  context;
    const auto make = [&](unsigned degree, const std::vector<Pole>& input) {
        const auto          count = unsigned(input.size());
        SmTArray<SmPoint3d> points;
        SmTArray<double>    weights, knots;
        SmTArray<ULONG>     mult;
        for (const auto& p : input) {
            points.Add(SmPoint3d(p[0], p[1], p[2]));
            weights.Add(p[3]);
        }
        knots.Add(0.);
        mult.Add(degree + 1);
        if (count > degree + 1) {
            knots.Add(.375);
            mult.Add(count - degree - 1);
        }
        knots.Add(1.);
        mult.Add(degree + 1);
        SmBSplineCurve* raw = nullptr;
        if (SmBSplineCurve::CreateCanonical(
                context,
                3,
                degree,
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
        return std::unique_ptr<SmBSplineCurve>(raw);
    };
    const auto        curve   = make(degree, profile);
    const auto        rail    = translate ? make(pathDegree, trajectory) : nullptr;
    SmBSplineSurface* surface = nullptr;
    const SmPoint3d   center(origin[0], origin[1], origin[2]);
    const SmVector3d  direction(axis[0], axis[1], axis[2]);
    const auto        start   = Clock::now();
    const auto        status  = translate
                                    ? SmBSplineSurface::CreateSweepSurface(
                                  context, curve.get(), rail.get(), nullptr, TRUE, 1.e-5, surface)
                                    : SmBSplineSurface::CreateSurfOfRevolution(
                                  context, curve.get(), center, direction, angle, surface, swap);
    const bool        success = status == SM_SUCCESS && surface;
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
            throw std::runtime_error("Missing sweep knots");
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
                throw std::runtime_error("Missing sweep control");
            }
            Write(p.x);
            Write(p.y);
            Write(p.z);
            Write(w);
        }
    }
#else
    using namespace XOS::TS::Solid;
    const auto make = [](unsigned degree, const std::vector<Pole>& input) {
        const auto          count = unsigned(input.size());
        std::vector<double> knots(degree + 1, 0.);
        knots.insert(knots.end(), count - degree - 1, .375);
        knots.insert(knots.end(), degree + 1, 1.);
        std::vector<glm::dvec4> poles;
        for (const auto& p : input) {
            poles.emplace_back(p[0] * p[3], p[1] * p[3], p[2] * p[3], p[3]);
        }
        return Curve::Adopt(Basis::Create(degree, knots).value(), std::move(poles)).value();
    };
    const auto       curve = make(degree, profile);
    const auto       rail  = translate ? std::optional(make(pathDegree, trajectory)) : std::nullopt;
    const glm::dvec3 center(origin[0], origin[1], origin[2]), direction(axis[0], axis[1], axis[2]);
    const auto       start   = Clock::now();
    const auto       surface = translate ? Surface::TranslateNurbs(curve, *rail)
                                         : Surface::RevolveNurbs(curve, center, direction, angle, swap);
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
 * @param argv Optional --translate followed by an optional --time.
 * @return Zero for complete input.
 */
int main(int argc, char** argv) {
    const bool translate = argc >= 2 && std::string_view(argv[1]) == "--translate";
    const bool timing    = argc >= 2 && std::string_view(argv[argc - 1]) == "--time";
    if (argc != 1 + int(timing) + int(translate)) {
        return 1;
    }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    unsigned degree, count;
    while (std::cin >> std::ws && !std::cin.eof()) {
        if (!(std::cin >> degree >> count) || !degree || degree > 16 || count < degree + 1 ||
            count > 2 * degree + 1) {
            return 1;
        }
        Compare(degree, count, translate, timing);
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

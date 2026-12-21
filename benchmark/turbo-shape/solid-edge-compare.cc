/**
 * @file solid-edge-compare.cc
 * @brief Compares native edge positions, tangents and analytic circle frames with SMLib.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <numbers>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
#include <SmCircle.h>
#else
#include <solid/curve/recognition.h>
#endif

namespace {
#ifdef TS_REFERENCE_SMLIB
using Pole = NL_CPOINT;
#else
using namespace XOS::TS::Solid;
using Pole = glm::dvec4;
#endif

/**
 * @brief Writes Cartesian components without the padding of either vector implementation.
 * @param out First destination double.
 * @param p Three-dimensional point or direction.
 */
void Store(double* out, const auto& p) {
    out[0] = p.x;
    out[1] = p.y;
    out[2] = p.z;
}

/**
 * @brief Reads a contiguous buffer from the binary fixture stream.
 * @param values Destination array with known length.
 * @return True for a complete payload.
 */
bool Read(auto& values) {
    return bool(
        std::cin.read(reinterpret_cast<char*>(values.data()), values.size() * sizeof(values[0])));
}

}

/**
 * @brief Replays each query and times the analytic recognition separately.
 * @return Nonzero on invalid input or incomplete binary output.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    using Clock = std::chrono::steady_clock;
    std::chrono::nanoseconds elapsed{};
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#endif
    std::array<std::uint32_t, 2> header{};
    while (Read(header)) {
        const auto [degree, count] = header;
        if (degree == 0 || degree > 16 || count <= degree || count > 512) {
            return 1;
        }
        std::vector<double> knots(count + degree + 1);
        std::vector<Pole>   controls(count);
        if (!Read(knots)) {
            return 2;
        }
        for (auto& h : controls) {
            std::array<double, 4> p;
            if (!Read(p)) {
                return 3;
            }
            h.x = p[0];
            h.y = p[1];
            h.z = p[2];
            h.w = p[3];
        }
        std::array<double, 8> values;
        if (!Read(values)) {
            return 4;
        }
        std::array<double, 68> output{};
#ifdef TS_REFERENCE_SMLIB
        NL_KNOTVECTOR                         k{NL_INDEX(knots.size() - 1), knots.data()};
        NL_CPOLYGON                           p{NL_INDEX(count - 1), controls.data()};
        NL_CURVE                              source{&p, NL_DEGREE(degree), &k};
        const std::unique_ptr<SmBSplineCurve> curve(new (context) SmBSplineCurve(&source, 3, TRUE));
        SmCircle*                             circle = nullptr;
        const auto                            start  = Clock::now();
        const auto found = SmCircle::IsNurbCurveCircle(context, curve.get(), circle, values[0]);
        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        if (found) {
            output[0]         = 1.;
            const auto& frame = circle->GetPosition();
            Store(output.data() + 1, frame.GetOriginRef());
            Store(output.data() + 4, frame.GetZAxis());
            Store(output.data() + 7, frame.GetXAxisRef());
            output[10] = circle->GetRadius();
            output[11] = circle->GetSTEPInterval().GetMax() * (std::numbers::pi / 180.);
            delete circle;
        }
#else
        const auto curve =
            Curve::Adopt(Basis::Adopt(degree, std::move(knots)).value(), std::move(controls));
        if (!curve) {
            return 5;
        }
        const auto start = Clock::now();
        const auto arc   = RecognizeCircle(*curve, values[0]);
        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        if (arc) {
            output[0] = 1.;
            Store(output.data() + 1, arc->center_);
            Store(output.data() + 4, arc->axis_);
            Store(output.data() + 7, arc->reference_);
            output[10] = arc->radius_;
            output[11] = arc->end_;
        }
#endif
        for (std::size_t j = 1; j < values.size(); ++j) {
            auto*      out = output.data() + 12 + 8 * (j - 1);
            const auto t   = values[j];
#ifdef TS_REFERENCE_SMLIB
            /*
             * The public API calls Evaluate through the base pointer. Use its
             * default tangent flag, which differs from the derived declaration.
             */
            SmCurve*   base = curve.get();
            SmPoint3d  point;
            SmVector3d jet[2];
            if (base->EvaluatePoint(t, point) == SM_SUCCESS) {
                out[0] = 1.;
                Store(out + 1, point);
            }
            if (base->Evaluate(t, 1, TRUE, jet) == SM_SUCCESS &&
                jet[1].Unitize(FALSE) == SM_SUCCESS) {
                out[4] = 1.;
                Store(out + 5, jet[1]);
            }
#else
            if (const auto point = curve->Point(t)) {
                out[0] = 1.;
                Store(out + 1, *point);
            }
            if (const auto tangent = EdgeTangent(*curve, t)) {
                out[4] = 1.;
                Store(out + 5, *tangent);
            }
#endif
        }
        std::cout.write(reinterpret_cast<const char*>(output.data()), sizeof(output));
    }
    std::cerr << elapsed.count() << '\n';
    return !std::cin.eof() || std::cin.gcount() != 0 || !std::cout.flush();
}

/**
 * @file solid-closest-compare.cc
 * @brief Replays face queries against a separate loop over original NVIDIA derivatives.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>
#include <memory>
#else
#include <solid/query/face-projection.h>
#include <solid/topo/face-exact.h>
#endif

namespace {
#ifdef TS_REFERENCE_SMLIB
using Pole = NL_CPOINT;
#else
using namespace XOS::TS::Solid;
using Pole = glm::dvec4;
#endif

using Record = std::array<double, 9>;

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Contracts Cartesian coordinates in kernel order.
 * @param a Left vector.
 * @param b Right vector.
 * @return Scalar product.
 */
double Dot(const SmVector3d& a, const SmVector3d& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/**
 * @brief Evaluates the SolidCore local rule using only original NVIDIA surface calls.
 * @param patch External tensor net.
 * @param box Ordered U and V ends.
 * @param q World target followed by the initial UV seed.
 * @return Outcome, successful step count, UV, point and distance.
 */
Record Reference(
    const SmBSplineSurface&      patch,
    const std::array<double, 4>& box,
    const std::array<double, 5>& q) {
    constexpr double kEps = std::numeric_limits<double>::epsilon();
    double           x = std::clamp(q[3], box[0], box[1]), y = std::clamp(q[4], box[2], box[3]);
    double           previous = std::numeric_limits<double>::infinity();
    SmVector3d       d[9];
    for (int step = 1; step <= 64; ++step) {
        if (patch.Evaluate(SmPoint2d(x, y), 2, 2, TRUE, TRUE, TRUE, d) != SM_SUCCESS) {
            return {4.};
        }
        const auto&      p = d[0];
        const SmVector3d r{p.x - q[0], p.y - q[1], p.z - q[2]};
        const auto&      u  = d[3];
        const auto&      v  = d[1];
        const double     fu = Dot(r, u), fv = Dot(r, v);
        double           a = Dot(u, u) + Dot(r, d[6]), b = Dot(u, v) + Dot(r, d[4]),
               c           = Dot(v, v) + Dot(r, d[2]);
        double determinant = a * c - b * b;
        if (determinant <= 0. || a <= 0. || !std::isfinite(determinant)) {
            a           = Dot(u, u);
            b           = Dot(u, v);
            c           = Dot(v, v);
            determinant = a * c - b * b;
        }
        if (!(determinant > 0.) || !std::isfinite(determinant)) {
            return {2.};
        }
        const double s = std::clamp(x - (c * fu - b * fv) / determinant, box[0], box[1]);
        const double t = std::clamp(y - (a * fv - b * fu) / determinant, box[2], box[3]);
        const double stepSize =
            std::max(std::abs(s - x) / (1. + std::abs(x)), std::abs(t - y) / (1. + std::abs(y)));
        if (stepSize <= 4. * kEps || (stepSize <= std::sqrt(kEps) && stepSize >= .5 * previous)) {
            SmPoint3d hit{};
            if (patch.EvaluatePoint(SmPoint2d(s, t), hit) != SM_SUCCESS) {
                return {4.};
            }
            const SmVector3d delta{hit.x - q[0], hit.y - q[1], hit.z - q[2]};
            return {0., double(step), s, t, hit.x, hit.y, hit.z, std::sqrt(Dot(delta, delta))};
        }
        previous = stepSize;
        x        = s;
        y        = t;
    }
    return {3.};
}
#endif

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
 * @brief Reads eight targets per patch and records the timed projection loop separately.
 * @return Nonzero for malformed fixtures or stream failures.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    using Clock = std::chrono::steady_clock;
    std::chrono::nanoseconds     elapsed{};
    std::array<std::uint32_t, 4> header{};
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#endif
    while (Read(header)) {
        const auto [pu, pv, nu, nv] = header;
        if (!pu || !pv || pu > 16 || pv > 16 || nu <= pu || nv <= pv || nu > 512 || nv > 512) {
            return 1;
        }
        std::vector<double>   u(nu + pu + 1), v(nv + pv + 1);
        std::vector<Pole>     controls(nu * nv);
        std::array<double, 2> metadata{};
        if (!Read(u) || !Read(v) || !Read(metadata)) {
            return 2;
        }
        for (std::size_t j = 0; j < nv; ++j) {
            for (std::size_t i = 0; i < nu; ++i) {
                std::array<double, 4> p;
                if (!Read(p)) {
                    return 3;
                }
#ifdef TS_REFERENCE_SMLIB
                auto& h = controls[i * nv + j];
#else
                auto& h = controls[j * nu + i];
#endif
                h.x = p[0];
                h.y = p[1];
                h.z = p[2];
                h.w = p[3];
            }
        }

        std::array<Record, 8>                output{};
        std::array<std::array<double, 5>, 8> requests;
        if (!Read(requests)) {
            return 4;
        }
        const std::array box{u[pu], u[nu], v[pv], v[nv]};
#ifdef TS_REFERENCE_SMLIB
        std::vector<NL_CPOINT*> rows(nu);
        for (std::size_t i = 0; i < nu; ++i) {
            rows[i] = controls.data() + i * nv;
        }
        const std::unique_ptr<SmBSplineSurface> patch(new (context) SmBSplineSurface(
            nu - 1, nv - 1, pu, pv, u.size() - 1, v.size() - 1, rows.data(), u.data(), v.data()));
        const auto                              start = Clock::now();
        for (std::size_t i = 0; i < 8; ++i) {
            auto& target = requests[i];
            if (i < 4) {
                target[3] = .5 * (box[0] + box[1]);
                target[4] = .5 * (box[2] + box[3]);
            }
            output[i] = Reference(*patch, box, target);
        }
        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
#else
        const auto surface = Surface::Nurbs(Tensor{
            {Basis::Adopt(pu, std::move(u)).value(), Basis::Adopt(pv, std::move(v)).value()},
            std::move(controls)
        });
        const auto query   = FaceProjection::Create(
            surface, {glm::dvec2(box[0], box[1]), glm::dvec2(box[2], box[3])});
        if (!query) {
            return 5;
        }
        double turn = 0.;
        if (metadata[0] < 0.) {
            const auto reversed =
                FaceExact{
                    AxialForm{AxialKind::LINEAR, metadata[1], metadata[1]},
                    surface
            }
                    .FormTurns();
            turn = reversed ? double(*reversed) : -1.;
        }
        std::array<glm::dvec3, 8>   points;
        std::array<glm::dvec2, 4>   guesses;
        std::array<SurfacePoint, 8> results;
        for (std::size_t i = 0; i < 8; ++i) {
            const auto& q = requests[i];
            points[i]     = {q[0], q[1], q[2]};
            if (i >= 4) {
                guesses[i - 4] = {q[3], q[4]};
            }
        }
        const auto start = Clock::now();
        if (!query->Closest(std::span(points).first(4), std::span(results).first(4)) ||
            !query->Closest(std::span(points).last(4), std::span(results).last(4), guesses)) {
            return 6;
        }
        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        for (std::size_t i = 0; i < 8; ++i) {
            const auto& hit = results[i];
            output[i]       = {
                double(hit.status_),
                hit ? double(hit.steps_) : 0.,
                hit.uv_.x,
                hit.uv_.y,
                hit.point_.x,
                hit.point_.y,
                hit.point_.z,
                hit.distance_,
                turn};
        }
#endif
        std::cout.write(reinterpret_cast<const char*>(output.data()), sizeof(output));
    }
    std::cerr << elapsed.count() << '\n';
    return std::cin.eof() && !std::cin.gcount() && std::cout ? 0 : 7;
}

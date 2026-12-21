/**
 * @file solid-plane-compare.cc
 * @brief Compares analytic plane frames and UV speeds with SMLib.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>
#include <SmPlane.h>
#else
#include <solid/query/planarity.h>
#include <solid/query/plane-recognition.h>
#include <solid/surface/tensor-evaluator.h>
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
 * @param argc Argument count including the program name.
 * @param argv Optional midpoint chart or bilinear position mode.
 * @return Nonzero on invalid input or incomplete binary output.
 */
int main(int argc, char** argv) {
    const bool chart  = argc == 2 && std::string_view(argv[1]) == "--chart";
    const bool points = argc == 2 && std::string_view(argv[1]) == "--points";
    if (argc != 1 && !chart && !points) {
        return 6;
    }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    using Clock = std::chrono::steady_clock;
    std::chrono::nanoseconds elapsed{};
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#endif
    std::array<std::uint32_t, 4> header{};
    while (Read(header)) {
        const auto [pu, pv, nu, nv] = header;
        if (!pu || !pv || pu > 16 || pv > 16 || nu <= pu || nv <= pv || nu > 512 || nv > 512) {
            return 1;
        }
        std::vector<double>   u(nu + pu + 1), v(nv + pv + 1);
        std::vector<Pole>     controls(nu * nv);
        std::array<double, 2> scale{};
        if (!Read(u) || !Read(v) || !Read(scale)) {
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
        std::array<double, 32> uv;
        std::array<double, 48> positions;
        if (points && !Read(uv)) {
            return 7;
        }
        std::array<double, 20> output{};
#ifdef TS_REFERENCE_SMLIB
        std::vector<NL_CPOINT*> rows(nu);
        for (std::size_t i = 0; i < nu; ++i) {
            rows[i] = controls.data() + i * nv;
        }
        if (points) {
            NL_CNET       poles{NL_INDEX(nu - 1), NL_INDEX(nv - 1), rows.data()};
            NL_KNOTVECTOR ku{NL_INDEX(u.size() - 1), u.data()},
                kv{NL_INDEX(v.size() - 1), v.data()};
            NL_SURFACE patch{&poles, NL_DEGREE(pu), NL_DEGREE(pv), &ku, &kv};
            const auto start = Clock::now();
            for (unsigned k = 0; k < 16; ++k) {
                NL_POINT value;
                if (N_SrfEvalPt(&patch, uv[k * 2], uv[k * 2 + 1], NL_LEFT, NL_LEFT, &value)) {
                    return 8;
                }
                Store(positions.data() + 3 * k, value);
            }
            elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
            std::cout.write(reinterpret_cast<const char*>(positions.data()), sizeof(positions));
            continue;
        }
        const std::unique_ptr<SmBSplineSurface> surface(new (context) SmBSplineSurface(
            nu - 1, nv - 1, pu, pv, u.size() - 1, v.size() - 1, rows.data(), u.data(), v.data()));
        if (chart) {
            /*
             * Export the original jet before any sketch-specific normalization.
             * The comparison script applies the independent control hull test.
             */
            const SmPoint2d uv((u[pu] + u[nu]) * .5, (v[pv] + v[nv]) * .5);
            SmPoint3d       point;
            SmVector3d      du, dv;
            if (surface->Evaluate1stDerivatives(uv, TRUE, TRUE, point, du, dv) == SM_SUCCESS) {
                output[0] = 1.;
                Store(output.data() + 1, point);
                Store(output.data() + 4, du);
                Store(output.data() + 7, dv);
            }
            std::cout.write(reinterpret_cast<const char*>(output.data()), 10 * sizeof(double));
            continue;
        }
        SmPlane*   plane = nullptr;
        const auto start = Clock::now();
        const auto found = SmPlane::IsNurbSurfacePlane(context, surface.get(), plane, scale[0]);
        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        if (found) {
            const auto& frame = plane->GetPosition();
            output[0]         = 1.;
            Store(output.data() + 1, frame.GetOriginRef());
            Store(output.data() + 4, frame.GetXAxisRef());
            Store(output.data() + 7, frame.GetYAxisRef());
            output[10] = plane->GetUVScale().x;
            output[11] = plane->GetUVScale().y;
            delete plane;
        }
        SmPoint3d  center;
        SmVector3d normal;
        output[12] = surface->IsPlanar(scale[1], &center, &normal, output.data() + 19) ? 1. : 0.;
        Store(output.data() + 13, center);
        Store(output.data() + 16, normal);
#else
        const auto surface = Surface::Nurbs(Tensor{
            {Basis::Adopt(pu, std::move(u)).value(), Basis::Adopt(pv, std::move(v)).value()},
            std::move(controls)
        });
        if (!surface) {
            return 4;
        }
        if (points) {
            const auto& net   = *surface.ControlNet();
            const auto  start = Clock::now();
            for (unsigned k = 0; k < 16; ++k) {
                glm::dvec3 value;
                if (!Detail::TensorEvaluator::Position(net, {uv[k * 2], uv[k * 2 + 1]}, value)) {
                    return 8;
                }
                Store(positions.data() + 3 * k, value);
            }
            elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
            std::cout.write(reinterpret_cast<const char*>(positions.data()), sizeof(positions));
            continue;
        }
        if (chart) {
            if (const auto frame = PlanarTensor(surface)) {
                output[0] = 1.;
                Store(output.data() + 1, frame->origin_);
                Store(output.data() + 4, frame->du_);
                Store(output.data() + 7, frame->dv_);
            }
            std::cout.write(reinterpret_cast<const char*>(output.data()), 10 * sizeof(double));
            continue;
        }
        const auto start = Clock::now();
        const auto plane = RecognizePlane(surface, scale[0]);
        elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        if (plane) {
            output[0] = 1.;
            Store(output.data() + 1, plane->frame_.origin_);
            Store(output.data() + 4, plane->frame_.du_);
            Store(output.data() + 7, plane->frame_.dv_);
            output[10] = plane->scale_.x;
            output[11] = plane->scale_.y;
        }
        const auto box = SurfacePlanarity(surface, scale[1]).value();
        output[12]     = box.planar_ ? 1. : 0.;
        Store(output.data() + 13, box.point_);
        Store(output.data() + 16, box.normal_);
        output[19] = box.deviation_;
#endif
        std::cout.write(reinterpret_cast<const char*>(output.data()), sizeof(output));
    }
    std::cerr << elapsed.count() << '\n';
    return !std::cin.eof() || std::cin.gcount() != 0 || !std::cout.flush();
}

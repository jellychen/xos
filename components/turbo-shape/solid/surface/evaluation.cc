/**
 * @file evaluation.cc
 * @brief Evaluates exact surface derivatives and reuses directional work across tensor grids.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "surface.h"

#include "tensor-evaluator.h"

#include "solid/execution.h"
#include "solid/nurbs/homogeneous.h"

#include <atomic>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
using Point   = glm::dvec3;
using Control = glm::dvec4;

/**
 * @brief Triangular storage indexed by U and V derivative order.
 */
template <unsigned Order>
using Table = std::array<std::array<Point, Order + 1>, Order + 1>;

/**
 * @brief Differentiates a rotated curve by repeated cross products around its axis.
 * @param form Profile and affine transform.
 * @param uv Profile coordinate and angle in the requested axis order.
 * @param result Mixed partial derivatives.
 * @return True when the profile can be evaluated.
 */
template <unsigned Order>
bool Turn(const Revolution& form, glm::dvec2 uv, Table<Order>& result) noexcept {
    const double angle   = form.swap_ ? uv.x : uv.y;
    const auto   profile = form.profile_.Jet(form.swap_ ? uv.y : uv.x, Order);
    if (!profile) {
        return false;
    }
    const double sine = std::sin(angle), cosine = std::cos(angle);
    const auto&  axis = form.axis_;
    for (unsigned i = 0; i <= Order; ++i) {
        const auto x = i ? (*profile)[i] : (*profile)[0] - form.origin_;
        auto       radial =
            x * cosine + glm::cross(axis, x) * sine + axis * (glm::dot(axis, x) * (1. - cosine));
        for (unsigned j = 0; j <= Order - i; ++j) {
            const auto homogeneous =
                i + j ? Control(radial, 0.) : Control(form.origin_ + radial, 1.);
            result[form.swap_ ? j : i][form.swap_ ? i : j] = Point(form.transform_ * homogeneous);
            radial                                         = glm::cross(axis, radial);
        }
    }
    return true;
}

/**
 * @brief Computes analytic derivatives of a circular profile or linear generator.
 * @param form Normalized local frame.
 * @param uv Longitude and profile coordinate.
 * @param result Cartesian partials.
 */
template <unsigned Order>
void AxialSample(const AxialForm& form, glm::dvec2 uv, Table<Order>& result) noexcept {
    const auto radial  = std::cos(uv.x) * form.x_ + std::sin(uv.x) * glm::cross(form.z_, form.x_);
    const auto tangent = glm::cross(form.z_, radial);
    const std::array<Point, 4> basis{radial, tangent, -radial, -tangent};
    std::array<double, 5>      radius{}, height{};
    if (form.kind_ == AxialKind::LINEAR) {
        radius[1] = (form.end_radius_ - form.radius_) / form.height_;
        radius[0] = uv.y == form.height_ ? form.end_radius_ : form.radius_ + uv.y * radius[1];
        height[0] = uv.y;
        height[1] = 1.;
    } else {
        const bool   sphere = form.kind_ == AxialKind::SPHERE;
        const double r      = sphere ? form.radius_ : form.end_radius_;
        const double x =
            sphere && std::abs(uv.y) == std::numbers::pi / 2. ? 0. : r * std::cos(uv.y);
        const double y = r * std::sin(uv.y);
        radius         = {sphere ? x : form.radius_ + x, -y, -x, y, x};
        height         = {y, x, -y, -x, y};
    }
    for (unsigned j = 0; j <= Order; ++j) {
        result[0][j] = radial * radius[j] + form.z_ * height[j];
        for (unsigned i = 1; i <= Order - j; ++i) {
            result[i][j] = basis[i % 4] * radius[j];
        }
    }
    result[0][0] += form.origin_;
}

/**
 * @brief Dispatches exactly once per point and rejects nonfinite outputs.
 * @param surface Immutable analytic or rational surface.
 * @param uv Native parameters.
 * @param result Zero-initialized output table.
 * @return True for a complete finite table.
 */
template <unsigned Order>
bool Evaluate(const Surface& surface, glm::dvec2 uv, Table<Order>& result) noexcept {
    if (!surface || !std::isfinite(uv.x) || !std::isfinite(uv.y)) {
        return false;
    }
    const auto* form = surface.Form();
    if (const auto* net = std::get_if<Tensor>(form)) {
        uv = surface.Domain().Wrap(uv);
        if constexpr (Order == 0) {
            return Detail::TensorEvaluator::Position(*net, uv, result[0][0]);
        } else if constexpr (Order == 4) {
            return Detail::TensorEvaluator(*net).Partials(uv, result);
        } else {
            const auto jet = Detail::TensorEvaluator(*net).Evaluate(uv.x, uv.y, Order == 2);
            if (!jet) {
                return false;
            }
            result[0][0] = jet->point_;
            result[1][0] = jet->du_;
            result[0][1] = jet->dv_;
            if constexpr (Order == 2) {
                result[2][0] = jet->duu_;
                result[1][1] = jet->duv_;
                result[0][2] = jet->dvv_;
            }
            return true;
        }
    } else if (const auto* plane = std::get_if<PlaneForm>(form)) {
        result[0][0] = plane->origin_ + uv.x * plane->du_ + uv.y * plane->dv_;
        if constexpr (Order > 0) {
            result[1][0] = plane->du_;
            result[0][1] = plane->dv_;
        }
    } else if (const auto* turn = std::get_if<Revolution>(form)) {
        if (!Turn<Order>(*turn, surface.Domain().Wrap(uv), result)) {
            return false;
        }
    } else {
        AxialSample<Order>(std::get<AxialForm>(*form), surface.Domain().Wrap(uv), result);
    }
    for (unsigned i = 0; i <= Order; ++i) {
        for (unsigned j = 0; j <= Order - i; ++j) {
            if (!Detail::Finite(result[i][j])) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Packs only the requested terms from a native derivative table.
 * @param values Triangular table.
 * @return Position and up to five derivatives.
 */
template <unsigned Order>
SurfaceJet Pack(const Table<Order>& values) noexcept {
    SurfaceJet jet;
    jet.point_ = values[0][0];
    if constexpr (Order >= 1) {
        jet.du_ = values[1][0];
        jet.dv_ = values[0][1];
    }
    if constexpr (Order == 2) {
        jet.duu_ = values[2][0];
        jet.duv_ = values[1][1];
        jet.dvv_ = values[0][2];
    }
    return jet;
}

/**
 * @brief Runs the fixed-order implementation.
 * @param surface Surface to evaluate.
 * @param uv Native parameters.
 * @return Completed jet or failure.
 */
template <unsigned Order>
std::optional<SurfaceJet> Sample(const Surface& surface, glm::dvec2 uv) noexcept {
    Table<Order> values{};
    if (!Evaluate<Order>(surface, uv, values)) {
        return {};
    }
    return Pack<Order>(values);
}

}

/**
 * @brief Requests no derivative rows for a position query.
 * @param u U parameter.
 * @param v V parameter.
 * @return Position or failure.
 */
std::optional<glm::dvec3> Surface::Point(double u, double v) const noexcept {
    Table<0> values{};
    if (!Evaluate<0>(*this, {u, v}, values)) {
        return {};
    }
    return values[0][0];
}

/**
 * @brief Selects the minimum order of analytic differentiation.
 * @param u U parameter.
 * @param v V parameter.
 * @param order Largest requested order.
 * @return Cartesian jet or no value for invalid input.
 */
std::optional<SurfaceJet> Surface::Jet(double u, double v, unsigned order) const noexcept {
    if (order == 2) {
        return Sample<2>(*this, {u, v});
    }
    if (order == 1) {
        return Sample<1>(*this, {u, v});
    }
    if (order == 0) {
        return Sample<0>(*this, {u, v});
    }
    return {};
}

/**
 * @brief Evaluates the full triangular table for continuity analysis.
 * @param u First parameter.
 * @param v Second parameter.
 * @return All partials through order four.
 */
std::optional<SurfacePartials> Surface::Partials(double u, double v) const noexcept {
    SurfacePartials values{};
    if (!Evaluate<4>(*this, {u, v}, values)) {
        return {};
    }
    return values;
}

/**
 * @brief Batches a tensor product without changing the requested derivative data.
 * @param u Column parameters.
 * @param v Row parameters.
 * @param order Derivative order through two.
 * @return U-fastest contiguous samples, empty on failure.
 */
std::vector<SurfaceJet>
Surface::SampleGrid(std::span<const double> u, std::span<const double> v, unsigned order) const {
    std::vector<SurfaceJet> output;
    if (!SampleGrid(u, v, output, order)) {
        return {};
    }
    return output;
}

/**
 * @brief Retains caller capacity across frames and never publishes partial jets.
 * @param u Independent column coordinates.
 * @param v Independent row coordinates.
 * @param output Reusable scratch storage.
 * @param order Maximum derivative to evaluate.
 * @return Success for a fully evaluated grid.
 */
bool Surface::SampleGrid(
    std::span<const double>  u,
    std::span<const double>  v,
    std::vector<SurfaceJet>& output,
    unsigned                 order) const {
    if (!*this || u.empty() || v.empty() || order > 2 || u.size() > output.max_size() / v.size()) {
        output.clear();
        return false;
    }
    output.reserve(u.size() * v.size());
    const auto* net = std::get_if<Tensor>(Form());
    if (net) {
        const auto        grain = std::max<std::size_t>(1, 4096 / u.size());
        std::atomic<bool> failed{false};
        output.resize(u.size() * v.size());
        Detail::ForRows(v.size(), grain, [&](std::size_t first, std::size_t last) {
            auto destination =
                std::span(output).subspan(first * u.size(), (last - first) * u.size());
            const auto rows    = v.subspan(first, last - first);
            const bool success = order == 0 ? Detail::TensorEvaluator::Positions(
                                                  *net, Domain(), u, rows, destination)
                                            : Detail::TensorEvaluator(*net).Grid(
                                                  Domain(), u, rows, destination, order == 2);
            if (!success) {
                failed = true;
            }
        });
        if (failed) {
            output.clear();
            return false;
        }
    } else {
        output.clear();
        for (double y : v) {
            for (double x : u) {
                const auto sample = Jet(x, y, order);
                if (!sample) {
                    output.clear();
                    return false;
                }
                output.push_back(*sample);
            }
        }
    }
    return true;
}

}

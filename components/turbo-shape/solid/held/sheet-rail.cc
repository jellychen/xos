/**
 * @file sheet-rail.cc
 * @brief Constructs natural rotational frame changes and world-space sweep tensors.
 * @details Adapted from SMLib SmPrimitiveCreation and SmAxis2Placement. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "sheet-rail.h"
#include "solid/affine/orthogonal.h"
#include "solid/curve/curve-values.h"
#include "solid/runtime/work-scope.h"
#include "solid/surface/translation-net.h"

#include <algorithm>
#include <array>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point  = glm::dvec3;
using Pole   = glm::dvec4;
using Matrix = glm::dmat3;

/**
 * @brief Inverts an orthogonal placement and restores its implicit unit Z axis.
 * @param frame Right-handed orthogonal matrix.
 * @return Inverse orientation reconstructed from two stored axes.
 */
Matrix Inverted(const Matrix& frame) {
    auto       result = glm::transpose(frame);
    const auto z      = glm::cross(result[0], result[1]);
    result[2]         = z / glm::length(z);
    return result;
}

/**
 * @brief Applies the two displacement and orientation stages in their original order.
 * @param points Homogeneous poles modified in place.
 * @param linear Placement rotation.
 * @param shift World translation following the rotation.
 */
void Transform(std::span<Pole> points, const Matrix& linear, Point shift) {
    const auto near = [](Point v) {
        return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)}) <= 1.e-12;
    };
    if (near(shift) && near(linear[0] - Point(1., 0., 0.)) && near(linear[1] - Point(0., 1., 0.))) {
        return;
    }
    for (auto& p : points) {
        const auto q       = Point(p) / p.w;
        const auto rotated = q.x * linear[0] + q.y * linear[1] + q.z * linear[2];
        p                  = Pole((rotated + shift) * p.w, p.w);
    }
}

/**
 * @brief Applies the two endpoint frames of the unscaled degree-one N_CreateSweepScale.
 * @param knots Linear trajectory basis.
 * @param path Rotated trajectory controls.
 * @param basis Section basis.
 * @param section Rotated section controls.
 * @return A ruled tensor in path-first order, with each section's original weights.
 */
std::optional<Tensor> FollowLine(
    const Basis&             knots,
    const std::vector<Pole>& path,
    const Basis&             basis,
    std::span<const Pole>    section) {
    const auto range = knots.Range();
    const auto start = CurveDerivatives<Point>(knots, path, range.x, 1, true, true);
    const auto end   = CurveDerivatives<Point>(knots, path, range.y, 1, true, true);
    if (!start || !end) {
        return {};
    }
    auto  x = (*start)[1];
    Point y{}, z{};
    if (!OrthogonalFrame(x, y, z)) {
        return {};
    }
    /*
     * SMLib builds the initial binormal with MakeUnitOrthoVectors, then
     * N_CreateBVectors normalizes it and projects it onto the end normal plane.
     * The two normalizations use different rounding even on a straight line.
     */
    const auto   normalized = [](Point p) { return p * (1. / glm::length(p)); };
    const auto   a = normalized((*start)[1]), b = normalized((*end)[1]);
    const auto   c = normalized(z), d = normalized(c - glm::dot(c, b) * b);
    const Matrix first(a, glm::cross(c, a), c), last(b, glm::cross(d, b), d);
    Tensor       net{
              {knots, basis},
              {}
    };
    net.controls_.reserve(2 * section.size());
    for (const auto h : section) {
        const auto p = Point(h) / h.w;
        net.controls_.emplace_back((first * p + (*start)[0]) * h.w, h.w);
        net.controls_.emplace_back((last * p + (*end)[0]) * h.w, h.w);
    }
    return net;
}
}

/**
 * @brief Moves the path start to the origin and the initial tangent onto X.
 * @param path Positive clamped trajectory.
 * @param start Base of the entire traversal.
 * @return True when the initial tangent defines a frame.
 */
bool SheetRail::Prepare(const Curve& path, Point start) {
    const auto poles = path.Controls();
    const auto a     = Point(poles.front()) / poles.front().w;
    offset_          = a - start;
    local_.assign(poles.begin(), poles.end());
    Transform(local_, Matrix(1.), -a);
    const auto& basis = path.Space();
    const auto  jet   = CurveDerivatives<Point>(basis, local_, basis.Range().x, 1, true, true);
    if (!jet) {
        return false;
    }
    auto  x = (*jet)[1];
    Point y{}, z{};
    if (!OrthogonalFrame(x, y, z)) {
        return false;
    }
    z = glm::cross(x, y);
    if (!Unitize(z)) {
        return false;
    }
    to_   = Inverted(Matrix(x, y, z));
    from_ = Inverted(to_);
    Transform(local_, to_, Point{});
    return !WorkScope::Cancelled();
}

/**
 * @brief Applies the profile and trajectory placements independently before adding the curves.
 * @param profile Span in world coordinates.
 * @param origin First point of this sketch chain.
 * @param knots Native path basis.
 * @param follow Put the path in U on a linear following sweep.
 * @return Untrimmed wall at the starting profile, or failure.
 */
Surface SheetRail::Wall(const Curve& profile, Point origin, const Basis& knots, bool follow) const {
    std::array<Pole, 32> storage;
    const auto           input = profile.Controls();
    std::vector<Pole>    extra;
    if (input.size() > storage.size()) {
        extra.resize(input.size());
    }
    auto section = extra.empty() ? std::span(storage).first(input.size()) : std::span(extra);
    std::ranges::copy(input, section.begin());
    Transform(section, Matrix(1.), -origin);
    Transform(section, to_, Point{});
    /*
     * The composite constructor reads Cartesian controls and weights separately.
     * Restore homogeneous controls before the surface constructor consumes them.
     */
    for (auto& h : section) {
        if (h.w != 1.) {
            h = Pole((Point(h) * (1. / h.w)) * h.w, h.w);
        }
    }
    auto net = follow ? FollowLine(knots, local_, profile.Space(), section)
                      : TranslationNet(profile.Space(), section, knots, local_);
    if (!net) {
        return {};
    }
    Transform(net->controls_, from_, Point{});
    Transform(net->controls_, Matrix(1.), origin + offset_);
    return Surface::Nurbs(std::move(*net));
}

}

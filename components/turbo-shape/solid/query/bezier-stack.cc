/**
 * @file bezier-stack.cc
 * @brief Loads and splits clamped Bezier tensors in N_SrfSplit order.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#include "bezier-stack.h"

#include <algorithm>
#include <cmath>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail {

/**
 * @brief Updates the two endpoint knot runs without reallocating a matching slot.
 * @param slot Optional stored tensor.
 * @param u First knot interval.
 * @param v Second knot interval.
 * @param width Number of U controls.
 * @param height Number of V controls.
 * @return Writable tensor with the requested support.
 */
Tensor& BezierStack::Prepare(
    std::optional<Tensor>& slot,
    glm::dvec2             u,
    glm::dvec2             v,
    unsigned               width,
    unsigned               height) {
    if (!slot || slot->basis_[0].Count() != width || slot->basis_[1].Count() != height) {
        slot.emplace(Tensor{
            {Basis(width - 1, std::vector<double>(2 * width)),
             Basis(height - 1, std::vector<double>(2 * height))},
            std::vector<glm::dvec4>(width * height)
        });
    }
    for (int axis = 0; axis < 2; ++axis) {
        auto&      basis  = slot->basis_[axis];
        const auto range  = axis ? v : u;
        const auto middle = basis.knots_.begin() + basis.Count();
        std::fill(basis.knots_.begin(), middle, range.x);
        std::fill(middle, basis.knots_.end(), range.y);
    }
    return *slot;
}

/**
 * @brief Transposes a decomposed span into the native U-fast control layout.
 * @param u First knot interval.
 * @param v Second knot interval.
 * @param width Number of U controls.
 * @param height Number of V controls.
 * @param poles Decomposed homogeneous controls.
 * @return Root net on success.
 */
Tensor* BezierStack::Begin(
    glm::dvec2                  u,
    glm::dvec2                  v,
    unsigned                    width,
    unsigned                    height,
    std::span<const glm::dvec4> poles) {
    if (width < 2 || width > 17 || height < 2 || height > 17 || poles.size() != width * height ||
        !(u.x < u.y && v.x < v.y) || !std::isfinite(u.y - u.x) || !std::isfinite(v.y - v.x)) {
        return nullptr;
    }
    auto& net = Prepare(root_, u, v, width, height);
    for (unsigned i = 0; i < width; ++i) {
        for (unsigned j = 0; j < height; ++j) {
            net.controls_[j * width + i] = poles[i * height + j];
        }
    }
    return &net;
}

/**
 * @brief Writes each shared de Casteljau row to the lower and upper children.
 * @param patch Current Bezier tensor, replaced by its lower part.
 * @param depth Current subdivision level.
 * @param axis Split direction.
 * @param cut Interior knot.
 * @return Pending upper part, valid until the slot is reused.
 */
Tensor* BezierStack::Split(Tensor& patch, unsigned depth, unsigned axis, double cut) {
    if (depth >= pending_.size() || axis > 1 || !root_) {
        return nullptr;
    }
    const auto width = patch.basis_[0].Degree() + 1, height = patch.basis_[1].Degree() + 1;
    if (patch.basis_[0].Count() != width || patch.basis_[1].Count() != height ||
        patch.controls_.size() != width * height) {
        return nullptr;
    }
    auto&      basis = patch.basis_[axis];
    const auto range = basis.Range();
    if (!(cut > range.x && cut < range.y)) {
        return nullptr;
    }
    const double alpha = (cut - range.x) / (range.y - range.x);
    auto         u = patch.basis_[0].Range(), v = patch.basis_[1].Range();
    (axis ? v : u).x = cut;
    auto& upper      = Prepare(pending_[depth], u, v, width, height);
    std::fill(basis.knots_.begin() + basis.Count(), basis.knots_.end(), cut);
    const unsigned degree = basis.Degree(), step = axis ? width : 1, rows = axis ? width : height;
    std::array<glm::dvec4, 17> work;
    for (unsigned i = 0; i < rows; ++i) {
        const unsigned start = axis ? i : i * width;
        auto*          left  = patch.controls_.data() + start;
        auto*          right = upper.controls_.data() + start;
        for (unsigned j = 0; j <= degree; ++j) {
            work[j] = left[j * step];
        }
        right[degree * step] = work[degree];
        for (unsigned k = 1; k <= degree; ++k) {
            for (unsigned j = 0; j <= degree - k; ++j) {
                work[j] = alpha * work[j + 1] + (1. - alpha) * work[j];
            }
            left[k * step]             = work[0];
            right[(degree - k) * step] = work[degree - k];
        }
    }
    return &upper;
}

}

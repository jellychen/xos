/**
 * @file refinement.cc
 * @brief Edits exact NURBS nets with one refinement table for all rows or columns.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "surface.h"

#include "solid/execution.h"
#include "solid/held/proof-definition.h"
#include "solid/nurbs/refinement.h"

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Applies one knot edit across the net, preserving the other parameter direction.
 * @param source Validated tensor surface.
 * @param axis Direction of the edit.
 * @param edit Precomputed local weights.
 * @param basis Target parameter direction.
 * @return A new independent surface, empty if the edited controls are invalid.
 */
Surface Refine(const Tensor& source, unsigned axis, const Detail::Refinement& edit, Basis&& basis) {
    const auto rows   = source.basis_[1 - axis].Count();
    const auto before = source.basis_[axis].Count(), after = basis.Count();
    if (after > source.controls_.max_size() / rows) {
        return {};
    }
    const auto              stride = axis ? rows : 1u;
    const auto              read = axis ? 1u : before, write = axis ? 1u : after;
    std::vector<glm::dvec4> controls(rows * after);
    Detail::ForRows(
        rows, std::max<std::size_t>(8, 4096 / after), [&](std::size_t first, std::size_t last) {
            for (std::size_t i = first; i < last; ++i) {
                edit.Apply(source.controls_.data() + read * i, controls.data() + write * i, stride);
            }
        });
    if (axis == 0) {
        return Surface::Nurbs(Tensor{
            {std::move(basis), source.basis_[1]},
            std::move(controls)
        });
    }
    return Surface::Nurbs(Tensor{
        {source.basis_[0], std::move(basis)},
        std::move(controls)
    });
}
}

/**
 * @brief Adds a knot shared by all polygons along the chosen direction.
 * @param axis Zero for U or one for V.
 * @param t Native knot.
 * @return Refined tensor patch on success.
 */
Surface Surface::Insert(unsigned axis, double t) const {
    const auto* net = std::get_if<Tensor>(Form());
    if (!net || axis > 1) {
        return {};
    }
    Detail::Refinement edit;
    auto               basis = edit.Insert(net->basis_[axis], t);
    if (!basis) {
        return {};
    }
    auto refined = Refine(*net, axis, edit, std::move(*basis));
    if (const auto* claim = Detail::ProofDefinition::Find(*this)) {
        return claim->Bind(refined);
    }
    return refined;
}

/**
 * @brief Restricts an exact patch to a native interval in one direction.
 * @param axis Zero for U or one for V.
 * @param start First retained parameter.
 * @param end Last retained parameter.
 * @return Clamped tensor patch on success.
 */
Surface Surface::Segment(unsigned axis, double start, double end) const {
    const auto* net = std::get_if<Tensor>(Form());
    if (!net || axis > 1) {
        return {};
    }
    Detail::Refinement edit;
    auto               basis = edit.Segment(net->basis_[axis], start, end);
    if (!basis) {
        return {};
    }
    auto part = Refine(*net, axis, edit, std::move(*basis));
    if (const auto* claim = Detail::ProofDefinition::Find(*this)) {
        return claim->Bind(part);
    }
    return part;
}

/**
 * @brief Extracts both closed parameter intervals without merging discontinuous limits.
 * @param axis Zero for U or one for V.
 * @param t Interior parameter.
 * @return Both patches together, or two empty handles.
 */
std::pair<Surface, Surface> Surface::Split(unsigned axis, double t) const {
    if (!std::get_if<Tensor>(Form()) || axis > 1) {
        return {};
    }
    const auto range = *domain_.range_[axis];
    if (!(range.x < t && t < range.y)) {
        return {};
    }
    auto left = Segment(axis, range.x, t), right = Segment(axis, t, range.y);
    if (!left || !right) {
        return {};
    }
    return {std::move(left), std::move(right)};
}

}

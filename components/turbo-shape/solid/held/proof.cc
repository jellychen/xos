/**
 * @file proof.cc
 * @brief Replays sampled sheet definitions without mutating the held body.
 * @details Adapted from SolidCraft kernel-solidcore rigor and SolidCore blend_definition.
 * See solid/NOTICE.
 */

#include "held-body.h"
#include "proof-definition.h"

#include "solid/runtime/work-scope.h"
#include "solid/topo/trim-geometry.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid {
namespace {
using Definition = Detail::ProofDefinition;

/**
 * @brief Intersects requested ids with the pending list, preserving native record order.
 * @param body Read-only solid.
 * @param requested Absent for the whole body, present for a possibly empty subset.
 * @return One result per selected pending face, or no value if a proof was interrupted.
 */
std::optional<FaceProofs> Run(
    const Body&                                   body,
    std::optional<std::span<const std::uint64_t>> requested) {
    FaceProofs  out;
    const auto& geometry = body.Shell().geometry_;
    if (!geometry || (requested && requested->empty())) {
        return out;
    }
    std::vector<std::uint8_t> selected;
    const auto&               faces = geometry->surfaces_;
    if (requested) {
        selected.resize(faces.size());
        for (const auto id : *requested) {
            if (id < selected.size()) {
                selected[id] = 1;
            }
        }
    }
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (requested && !selected[i]) {
            continue;
        }
        const auto* claim = Definition::Find(faces[i]);
        if (!claim) {
            continue;
        }
        if (WorkScope::Cancelled()) {
            return {};
        }
        const auto error = claim->Error(faces[i]);
        if (WorkScope::Cancelled()) {
            return {};
        }
        Certainty state = Certainty::UNCHECKED;
        if (std::isfinite(error)) {
            if (error <= claim->bound_) {
                state = Certainty::PROVED;
            } else if (error <= 10. * claim->bound_) {
                state = Certainty::CHECKED;
            }
        }
        out.emplace_back(i, state);
    }
    return out;
}
}

/**
 * @brief Attaches a sampled same-parameter offset to an immutable polynomial sheet.
 * @param net Bicubic approximation.
 * @param base Positive-weight source tensor.
 * @param distance Signed offset in world units.
 * @param bound Estimated positional error.
 * @return Support with deferred proof or an invalid surface for invalid records.
 */
Surface SampledOffset(const Surface& net, const Surface& base, double distance, double bound) {
    const auto* g = net.ControlNet();
    const auto* s = base.ControlNet();
    if (!g || !s || Definition::Find(net) || Definition::Find(base) || !std::isfinite(distance) ||
        !std::isfinite(bound) || bound < 0.) {
        return {};
    }
    for (unsigned a = 0; a < 2; ++a) {
        const auto& source = s->basis_[a];
        const auto& fitted = g->basis_[a];
        if (!source.IsClamped() || !fitted.IsClamped() || fitted.Degree() != 3 ||
            source.Range().x > fitted.Range().x || source.Range().y < fitted.Range().y) {
            return {};
        }
    }
    if (!std::ranges::all_of(g->controls_, [](const auto& point) { return point.w == 1.; }) ||
        !std::ranges::all_of(s->controls_, [](const auto& point) { return point.w > 0.; })) {
        return {};
    }
    return Definition{base, distance, bound}.Bind(net);
}

/**
 * @brief Lists sampled faces in increasing topology order.
 * @return Pending local face ids, including those a prior read-only proof examined.
 */
std::vector<std::uint64_t> HeldBody::UncheckedFaces() const {
    std::vector<std::uint64_t> pending;
    if (const auto& geometry = body_.Shell().geometry_) {
        for (std::size_t i = 0; i < geometry->surfaces_.size(); ++i) {
            if (Definition::Find(geometry->surfaces_[i])) {
                pending.push_back(i);
            }
        }
    }
    return pending;
}

/**
 * @brief Rechecks all recorded approximations independently of the thread's construction policy.
 * @return Results for pending faces or no value on cancellation.
 */
std::optional<FaceProofs> HeldBody::Prove() const {
    return Run(body_, std::nullopt);
}

/**
 * @brief Rechecks a named subset of the recorded approximations.
 * @param faces Native face ids, possibly empty and unordered.
 * @return Results for selected pending faces or no value on cancellation.
 */
std::optional<FaceProofs> HeldBody::Prove(std::span<const std::uint64_t> faces) const {
    return Run(body_, faces);
}

}

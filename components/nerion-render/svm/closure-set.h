/**
 * @file closure-set.h
 * @brief Published scattering and emission programs for layered surfaces.
 */

#ifndef NXR_RENDER_SVM_CLOSURE_SET_H
#define NXR_RENDER_SVM_CLOSURE_SET_H

#include "surface-closure.h"

#include <array>
#include <mutex>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Flat, ordered closure list shared across draw snapshots.
 * @details Only the compiler mutates this list. Masks use dense indices
 * shared by all weight expressions at one intersection.
 */
struct ClosureSet {
    /**
     * @brief Independent lobes in stable graph traversal order.
     */
    std::vector<SurfaceClosure> leaves_;

    /**
     * @brief Require the scene backdrop when any reachable leaf can transmit light.
     */
    bool transmissive_{};

    /**
     * @brief Spatial factor maps read through the MASK instruction.
     */
    std::vector<std::shared_ptr<const Texture>> masks_;

    /**
     * @brief Obtain four forward image pages and a lossless instruction texture.
     * @return Immutable image bindings valid for the lifetime of this surface.
     * @throws std::length_error For graphs exceeding the device texture budget.
     */
    [[nodiscard]] const std::array<std::shared_ptr<const Texture>, 5>& ForwardImages() const;

private:

    /**
     * @brief Build texture-backed storage only on devices that consume this representation.
     */
    mutable std::once_flag                                forward_once_;
    mutable std::array<std::shared_ptr<const Texture>, 5> forward_images_{};
};

}

#endif

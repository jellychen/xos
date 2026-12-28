/**
 * @file closure-set.h
 * @brief Published scattering and emission programs for layered surfaces.
 */

#ifndef NXR_RENDER_SVM_CLOSURE_SET_H
#define NXR_RENDER_SVM_CLOSURE_SET_H

#include "surface-closure.h"

#include <array>
#include <mutex>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

struct SharedSignals;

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
     * @brief A reachable matte writes film alpha even when its current weight is zero.
     */
    bool holdout_{};

    /**
     * @brief A reachable portal requires a blended backdrop in the forward pass.
     */
    bool ray_portal_{};

    /**
     * @brief Filtered image views shared by the weight and material channel programs.
     */
    std::vector<std::shared_ptr<const Texture>> masks_;

    /**
     * @brief Forward camera depth view in the compact mask table, or no screen queries.
     */
    std::size_t depth_slot_{std::dynamic_extent};

    /**
     * @brief Optional three-plane ray query view, independent of AO in a mixed material.
     */
    std::size_t raycast_slot_{std::dynamic_extent};

    /**
     * @brief Preserve the published program and substitute only this camera's depth image.
     * @param depth Immutable projected camera depth shared by the draws in one frame.
     * @param rays Camera depth, placement ID and normal planes, null for AO alone.
     * @return Independent forward bindings with the original register layout.
     * @pre The material has a live screen-space query.
     */
    [[nodiscard]] std::shared_ptr<const ClosureSet> WithDepth(
        const std::shared_ptr<const Texture>& depth,
        const std::shared_ptr<const Texture>& rays) const;

    /**
     * @brief Prefix sampled in the mesh UV frame, followed by explicit-coordinate views.
     * @details A table without compiler metadata uses implicit coordinates throughout.
     */
    std::size_t static_mask_count_{std::dynamic_extent};

    /**
     * @brief Retain the source schedule and freeze just its live scalar inputs.
     * @param source Immutable authored closures before object substitution.
     * @param values Fixed object and transform uniforms for this placement.
     * @param attributes Named properties and stream selectors in graph slot order.
     * @pre Called on a fresh private copy before publication to any adapter.
     * @throws std::bad_alloc If scheduling or binding needs more storage.
     */
    void BindFragmentSignals(
        const ClosureSet&      source,
        const ObjectValues&    values,
        std::span<const float> attributes);

    /**
     * @brief Append the shared program and patch draw literals before texture relocation.
     * @param rows Device rows with any directory and descriptors already present.
     * @return Snapshot-owned template, or null with no appended rows on fallback.
     * @throws std::bad_alloc If the program or device rows cannot be allocated.
     */
    [[nodiscard]] const SharedSignals* AppendFragmentSignals(std::vector<glm::vec4>& rows) const;

    /**
     * @brief Borrow the shared template once all placement dependencies are available.
     * @return A snapshot-owned program or null when separate evaluation is preferable.
     * @throws std::bad_alloc If the program cannot be allocated.
     */
    [[nodiscard]] const SharedSignals* FragmentSignals() const;

    /**
     * @brief Borrow one joint weight and channel program for the current path event.
     * @details Unlike the fragment plan this retains Light Path counters, event flags
     * and all view-dependent inputs. A null result keeps the original leaf programs.
     * @return Immutable snapshot-owned schedule or null for independent evaluation.
     * @throws std::bad_alloc If the initial schedule cannot be allocated.
     */
    [[nodiscard]] const SharedSignals* PathSignals() const;

    /**
     * @brief Bind live placement uniforms without scheduling the original graph again.
     * @param source Unbound authored closure set retaining uniform identities.
     * @param values Captured transform and object fields.
     * @param attributes Scalar values and stream selectors in graph order.
     * @pre The destination is an unpublished copy of the source closure set.
     * @throws std::bad_alloc On schedule or private operand allocation failure.
     */
    void BindPathSignals(
        const ClosureSet&      source,
        const ObjectValues&    values,
        std::span<const float> attributes);

    /**
     * @brief Keep the original path programs when individual leaf execution is preferred.
     * @pre Call before publishing a new set or requesting its first path schedule.
     * @details This decision follows draw-specific object binding and leaves raster plans intact.
     */
    void KeepIndependentPaths();

    /**
     * @brief Obtain four forward image pages and a lossless instruction texture.
     * @return Immutable image bindings valid for the lifetime of this surface.
     * @throws std::length_error For graphs exceeding the device texture budget.
     */
    [[nodiscard]] const std::array<std::shared_ptr<const Texture>, 5>& ForwardImages() const;

private:

    /**
     * @brief Compile once before placement binding, including a negative result.
     * @return Shared template retained by this snapshot and all derived draws.
     * @throws std::bad_alloc On failure to allocate the compiled schedule.
     */
    [[nodiscard]] const std::shared_ptr<const SharedSignals>& SignalTemplate() const;

    /**
     * @brief Retain path and fragment schedules separately even when both share one graph.
     * @return Unbound template or the draw-private patched program, possibly empty.
     * @throws std::bad_alloc On first scheduling failure.
     */
    [[nodiscard]] const std::shared_ptr<const SharedSignals>& PathTemplate() const;

    /**
     * @brief Trace-only schedule including a cached rejection for unsafe or oversized graphs.
     */
    mutable std::once_flag                       path_once_;
    mutable std::shared_ptr<const SharedSignals> path_signals_;

    /**
     * @brief Live scalar operands in template patch order, empty for an unbound graph.
     */
    std::vector<float> signal_operands_;

    /**
     * @brief Share the result of the first compilation, including a rejected schedule.
     */
    mutable std::once_flag                       signals_once_;
    mutable std::shared_ptr<const SharedSignals> signals_;

    /**
     * @brief Build texture-backed storage only on devices that consume this representation.
     */
    mutable std::once_flag                                forward_once_;
    mutable std::array<std::shared_ptr<const Texture>, 5> forward_images_{};
};

}

#endif

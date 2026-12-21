/**
 * @file bezier-stack.h
 * @brief Reuses clamped knot and control arrays during tensor subdivision.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_BEZIER_STACK_H
#define TS_SOLID_QUERY_BEZIER_STACK_H

#include "solid/surface/tensor.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Stores one pending upper child per active subdivision level.
 */
class BezierStack {
public:

    /**
     * @brief Loads one Bezier strip cell into the root slot.
     * @param u First parameter interval.
     * @param v Second parameter interval.
     * @param width First control count.
     * @param height Second control count.
     * @param poles V-fast homogeneous net.
     * @return Mutable scratch tensor or null for an invalid span.
     */
    [[nodiscard]] Tensor* Begin(
        glm::dvec2                  u,
        glm::dvec2                  v,
        unsigned                    width,
        unsigned                    height,
        std::span<const glm::dvec4> poles);

    /**
     * @brief Replaces a patch by its lower child and saves the upper child.
     * @param patch Active scratch tensor.
     * @param depth Current zero-based recursion depth.
     * @param axis Zero for U or one for V.
     * @param cut Interior split parameter.
     * @return Upper child or null on an invalid split.
     */
    [[nodiscard]] Tensor* Split(Tensor& patch, unsigned depth, unsigned axis, double cut);

private:

    /**
     * @brief Reuses an existing clamped tensor or allocates a new slot on first use.
     * @param slot Scratch storage.
     * @param u First parameter interval.
     * @param v Second parameter interval.
     * @param width First control count.
     * @param height Second control count.
     * @return Scratch net with updated knots.
     */
    static Tensor& Prepare(
        std::optional<Tensor>& slot,
        glm::dvec2             u,
        glm::dvec2             v,
        unsigned               width,
        unsigned               height);

    std::optional<Tensor>                 root_;
    std::array<std::optional<Tensor>, 24> pending_;
};

}

#endif

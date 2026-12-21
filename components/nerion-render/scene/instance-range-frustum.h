/**
 * @file instance-range-frustum.h
 * @brief Reuse plane and model basis products when fine-culling translated mesh placements.
 */

#ifndef NXR_RENDER_SCENE_INSTANCE_RANGE_FRUSTUM_H
#define NXR_RENDER_SCENE_INSTANCE_RANGE_FRUSTUM_H

#include "../renderable/mesh-instance.h"
#include "camera/frustum.h"

#include <glm/gtc/type_ptr.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Fine-test one read-only placement range against its inherited geometry bound.
 * @details Build once for an intersecting range and share it across all candidate workers.
 */
class InstanceRangeFrustum final {
public:

    /**
     * @brief Cache the reference model and box products for the range's common basis.
     * @param world Mesh-local to world matrix, borrowed throughout the range.
     * @param reference Placement supplying the candidate shared basis, borrowed throughout the
     * range.
     * @param bounds Stable local bounds, including any inherited Morph deformation.
     * @param frustum Camera for this View, borrowed throughout the range.
     */
    InstanceRangeFrustum(
        const Matrix&         world,
        const MeshInstance&   reference,
        const GeometryBounds& bounds,
        const CameraFrustum&  frustum) noexcept
        : world_(world),
          reference_(reference),
          bounds_(bounds),
          frustum_(frustum),
          reference_model_(world * glm::make_mat4(reference.matrix_.data())) {
        if constexpr (alignof(glm::vec4) == alignof(float)) {
            box_ = frustum.PrepareBoxBasis(bounds, reference_model_);
        }
    }

    /**
     * @brief Cull one candidate and resolve the model of a surviving placement.
     * @param instance Slot with the same inherited geometry bound. Its basis may differ.
     * @param model Destination for the full model of a visible placement.
     * @return True when the placement remains visible and the model is valid.
     */
    [[nodiscard]] bool Resolve(const MeshInstance& instance, Matrix& model) const noexcept {
        if constexpr (alignof(glm::vec4) == alignof(float)) {
            // Bit equality includes signed zeros. Use the full product for a different basis.
            if (std::memcmp(
                    instance.matrix_.data(), reference_.matrix_.data(), kMatrixBasisBytes) == 0) {
                const auto origin =
                    TransformMatrixColumn(world_, glm::make_vec4(instance.matrix_.data() + 12));
                if (frustum_.Excludes(box_, origin)) {
                    return false;
                }
                model    = reference_model_;
                model[3] = origin;
                return true;
            }
        }
        model = world_ * glm::make_mat4(instance.matrix_.data());
        return !frustum_.Excludes(bounds_, model);
    }

private:

    /**
     * @brief Borrowed mesh transform and input basis, stable during collection of this range.
     */
    const Matrix&       world_;
    const MeshInstance& reference_;

    /**
     * @brief Borrowed local bound and camera for candidates with a different basis.
     */
    const GeometryBounds& bounds_;
    const CameraFrustum&  frustum_;

    /**
     * @brief World basis and packed GLM box terms shared by matching placements.
     */
    Matrix                  reference_model_;
    CameraFrustum::BoxBasis box_;
};

}  // namespace XOS::Nerion::Detail
#endif

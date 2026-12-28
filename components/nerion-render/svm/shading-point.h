/**
 * @file shading-point.h
 * @brief Supply world-space hit data to an SVM invocation without retaining a scene.
 */

#ifndef NXR_NERION_RENDER_SVM_SHADING_POINT_H
#define NXR_NERION_RENDER_SVM_SHADING_POINT_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Unperturbed geometry shared by the material inputs at a single hit.
 */
struct ShadingPoint {
    /**
     * @brief World-space position in scene units.
     */
    glm::vec3 position_{};

    /**
     * @brief Oriented shading normal before a closure applies its own normal map.
     */
    glm::vec3 normal_{};

    /**
     * @brief Oriented geometric normal of the primitive.
     */
    glm::vec3 geometric_{};

    /**
     * @brief Unit direction back to the previous ray vertex.
     */
    glm::vec3 incoming_{};

    /**
     * @brief First two corner weights in triangle order.
     */
    glm::vec2 parametric_{};

    /**
     * @brief Required full wire widths in world units and projected pixels.
     */
    glm::vec2 wire_width_{};

    /**
     * @brief Generated local-Z tangent projected using the unperturbed normal.
     */
    glm::vec3 tangent_{};

    /**
     * @brief Interpolated pointiness and unfiltered island ID.
     */
    glm::vec2 topology_{};

    /**
     * @brief Raw linear vertex RGBA and active color binding, independent of instance tint.
     */
    glm::vec4 vertex_color_{};
    unsigned  color_binding_{};

    /**
     * @brief Interpolated primary texture coordinates before any map transform.
     */
    glm::vec2 uv_{};

    /**
     * @brief World-space UV derivative with signed bitangent orientation in W.
     */
    glm::vec4 uv_tangent_{};

    /**
     * @brief Interpolated local position before applying any deformations.
     */
    glm::vec3 rest_position_{};

    /**
     * @brief Apply path tracing's signed nearest-texel convention to computed UVs.
     */
    bool path_sampling_{};

    /**
     * @brief Opaque scene and sample state borrowed for this hit only.
     * @details A null callback means the caller has no visibility structure.
     * The callback receives the context, unit axis, world distance and packed options.
     */
    const void* occlusion_context_{};
    float (*occlusion_)(const void*, glm::vec3, float, unsigned) noexcept {};

    /**
     * @brief Query the same borrowed endpoint for the nearest surface.
     * @details Arguments are the occlusion context, origin, direction, maximum
     * parameter, output selector and locality. Without a callback every ray misses.
     */
    float (*raycast_)(const void*, glm::vec3, glm::vec3, float, unsigned, bool) noexcept {};

    /**
     * @brief Estimate the world-space normal over a same-placement neighborhood.
     * @details Arguments are the endpoint, shading and geometric normals, radius,
     * sample count and front-facing state. Standalone evaluation uses the input frame.
     */
    glm::vec3 (*bevel_)(const void*, glm::vec3, glm::vec3, float, unsigned, bool) noexcept {};

    /**
     * @brief Resolve a geometry component using the instruction's immediate selector.
     * @param field Immediate selector in the Geometry instruction.
     * @param front True when the unflipped primitive normal faces the incoming ray.
     * @param slot Graph-local color layer, or component index for a rest position.
     * @return Requested scalar, or zero for an absent color attribute.
     */
    [[nodiscard]] float Read(unsigned field, bool front, unsigned slot) const noexcept {
        if (field < 3) {
            return position_[field];
        }
        if (field < 6) {
            return normal_[field - 3];
        }
        if (field < 9) {
            return geometric_[field - 6];
        }
        if (field < 12) {
            return incoming_[field - 9];
        }
        if (field == 12) {
            return float(!front);
        }
        if (field < 16) {
            if (field == 15) {
                return slot == 1 || slot == 2 ? wire_width_[slot - 1] : 0.f;
            }
            return parametric_[field - 13];
        }
        if (field < 19) {
            return tangent_[field - 16];
        }
        if (field <= 20) {
            return field == 19 ? topology_.x : topology_.y;
        }
        if (field == 31) {
            return slot < 3 ? rest_position_[slot] : 0.f;
        }
        if (field >= 27) {
            return field < 31 ? uv_tangent_[field - 27] : 0.f;
        }
        if (field >= 25) {
            return uv_[field - 25];
        }
        return color_binding_ >= 2 && (!slot || slot + 2 == color_binding_)
                   ? vertex_color_[field - 21]
                   : 0.f;
    }
};

}  // namespace XOS::Nerion::Detail

#endif

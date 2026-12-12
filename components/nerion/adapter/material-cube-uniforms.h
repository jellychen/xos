/**
 * @file material-cube-uniforms.h
 * @brief Pack the authored orientation and raster choices shared by material cubes.
 */

#ifndef NXR_ADAPTER_MATERIAL_CUBE_UNIFORMS_H
#define NXR_ADAPTER_MATERIAL_CUBE_UNIFORMS_H

#include "draw.h"

#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Match the GPU cube controls and rows of the inverse XYZ rotation.
 */
struct MaterialCubeUniforms {
    /**
     * @brief Reflectivity, refraction ratio, blend operation and mapping flags.
     */
    glm::vec4 controls_;

    /**
     * @brief Inverse rotation axes applied to a world-space ray.
     */
    glm::vec4 axis_x_;
    glm::vec4 axis_y_;
    glm::vec4 axis_z_;

    /**
     * @brief Resolve Euler rotation and per-draw mapping flags.
     * @param draw Packet carrying the capture and transparent face policy.
     * @param settings Authored cube material settings.
     * @param basic True when the vertex stage computes the Basic environment ray.
     * @return GPU-ready controls in register order.
     */
    [[nodiscard]] static MaterialCubeUniforms
    Pack(const Draw& draw, const MeshEnvironmentParameters& settings, bool basic) {
        /*
         * The columns of Rx Ry Rz become the rows of its inverse. Zero-strength
         * materials still override scene IBL and only need the control row.
         */
        Matrix      rotation{1};
        const auto& angles = settings.env_map_rotation_;
        if (settings.reflectivity_ != 0 && (angles.x_ != 0 || angles.y_ != 0 || angles.z_ != 0)) {
            rotation = glm::rotate(rotation, angles.x_, glm::vec3{1, 0, 0});
            rotation = glm::rotate(rotation, angles.y_, glm::vec3{0, 1, 0});
            rotation = glm::rotate(rotation, angles.z_, glm::vec3{0, 0, 1});
        }

        /*
         * A split transparent Basic draw needs both refracted rays. The fragment
         * selects one by physical facing when both commands share these uniforms.
         */
        const auto flags =
            unsigned(settings.env_map_mode_ == MeshEnvironmentParameters::Mapping::REFRACTION) |
            (unsigned(draw.cube_target_.has_value()) << 1) |
            (unsigned(basic && draw.Material().Side() == MaterialSide::BACK) << 2) |
            (unsigned(basic && draw.SplitsTransparentFaces()) << 3);
        return {
            {settings.reflectivity_,
             std::clamp(settings.refraction_ratio_, 0.0f, 1.0f),
             static_cast<float>(settings.combine_),
             float(flags)},
            rotation[0],
            rotation[1],
            rotation[2]
        };
    }
};

static_assert(sizeof(MaterialCubeUniforms) == 4 * sizeof(glm::vec4));

}  // namespace XOS::Nerion::Detail
#endif

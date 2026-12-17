/**
 * @file parameters-scoped.h
 * @brief Parameters scoped for geometry primitives.
 */

#ifndef TS_BASE_PARAMETERS_SCOPED_H
#define TS_BASE_PARAMETERS_SCOPED_H

#include "require.h"
#include "containers/noncopyable.h"
#include "math/vector.h"
#include "math/matrix.h"
#include "math/spatial/ray.h"

namespace XOS::TS {

/**
 * @brief Parameters scoped for geometry.
 */
class ParametersScoped final : public XOS::TS::Base::Noncopyable {
protected:

    /**
     * @brief Initializes the parameters scoped with its default state.
     */
    ParametersScoped() = default;

public:

    /**
     * @brief Retrieves the default of the parameters scoped.
     * @return Borrowed pointer to the default, valid while its owner retains the storage.
     */
    static ParametersScoped* Default();

    /**
     * @brief Arr f32.
     */
    std::array<float, 1024> arr_f32_;

    /**
     * @brief Arr vec2.
     */
    std::array<glm::vec2, 8> arr_vec2_;

    /**
     * @brief Arr vec3.
     */
    std::array<glm::vec3, 8> arr_vec3_;

    /**
     * @brief Arr vec4.
     */
    std::array<glm::vec4, 8> arr_vec4_;

    /**
     * @brief Arr mat2.
     */
    std::array<glm::mat2, 8> arr_mat2_;

    /**
     * @brief Arr mat3.
     */
    std::array<glm::mat3, 8> arr_mat3_;

    /**
     * @brief Arr mat4.
     */
    std::array<glm::mat4, 8> arr_mat4_;

    /**
     * @brief Location.
     */
    glm::vec3 location_ = {0, 0, 0};

    /**
     * @brief Component M.
     */
    glm::mat4 m_ = glm::mat4(1.0);

    /**
     * @brief Contiguous coordinate components.
     */
    glm::mat4 v_ = glm::mat4(1.0);

    /**
     * @brief Component P.
     */
    glm::mat4 p_ = glm::mat4(1.0);

    /**
     * @brief Component VP.
     */
    glm::mat4 vp_ = glm::mat4(1.0);

    /**
     * @brief Box.
     */
    glm::vec4 box_ = {0, 0, 0, 0};

    /**
     * @brief Camera location.
     */
    glm::vec3 camera_location_ = {0, 0, 0};

    /**
     * @brief Camera frustum near far.
     */
    glm::vec2 camera_frustum_near_far_ = {0, 0};

    /**
     * @brief Camera lookat target.
     */
    glm::vec3 camera_lookat_target_ = {0, 0, 0};

    /**
     * @brief Viewport size.
     */
    glm::vec3 viewport_size_ = {0, 0, 1};

    /**
     * @brief Pointer.
     */
    glm::vec2 pointer_ = {0, 0};

    /**
     * @brief Ray origin.
     */
    glm::vec3 ray_origin_ = {0, 0, 0};

    /**
     * @brief Ray dir.
     */
    glm::vec3 ray_dir_ = {0, 0, 0};

    /**
     * @brief Retrieves the ray.
     * @return Computed ray.
     */
    XOS::TS::Math3D::Ray GetRay() const {
        XOS::TS::Math3D::Ray ray;
        ray.SetOrigin(ray_origin_);
        ray.SetDir(ray_dir_);
        return ray;
    }
};

}

#endif

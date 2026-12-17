/**
 * @file ray-picker.cc
 * @brief Ray picker for geometry primitives.
 */

#include "ray-picker.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the ray picker from the supplied parameters.
 * @param ray Query ray in model coordinates.
 */
RayPicker::RayPicker(const Ray& ray) : ray_(ray) {
}

/**
 * @brief Retrieves the ray.
 * @return Borrowed ray reference, valid while the underlying storage is unchanged.
 */
const Ray& RayPicker::GetRay() const {
    return ray_;
}

/**
 * @brief Restores the initial state.
 * @param ray Query ray in model coordinates.
 */
void RayPicker::Reset(const Ray& ray) {
    /*
     * Reset the ray to the given ray.
     */
    ray_ = ray;
}

}

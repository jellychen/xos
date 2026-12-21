/**
 * @file cube.cc
 * @brief Bind a scene-mounted cube camera to its shared capture target.
 */

#include "cube.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Bind the camera to a target with one clipping interval for every face.
 * @param nearPlane Positive near distance in world units.
 * @param farPlane Greater far distance in world units, or positive infinity.
 * @param target Shared cubemap capture destination.
 * @throws std::invalid_argument If the target or clipping interval cannot be used.
 */
CubeCamera::CubeCamera(
    float                                   nearPlane,
    float                                   farPlane,
    std::shared_ptr<const CubeRenderTarget> target)
    : near_plane_(nearPlane), far_plane_(farPlane), target_(std::move(target)) {
    if (!target_ || !(nearPlane > 0) || !std::isfinite(nearPlane) || !(farPlane > nearPlane)) {
        throw std::invalid_argument("CubeCamera requires a target and a valid clipping interval");
    }
}

}  // namespace XOS::Nerion

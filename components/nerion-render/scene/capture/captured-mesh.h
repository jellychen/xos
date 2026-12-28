/**
 * @file captured-mesh.h
 * @brief World-space expansion of retained geometry and poses.
 */

#ifndef NXR_RENDER_SCENE_CAPTURE_CAPTURED_MESH_H
#define NXR_RENDER_SCENE_CAPTURE_CAPTURED_MESH_H

#include "captured-normal.h"
#include "scene-capture.h"

#include <cstdint>
#include <functional>

namespace XOS::Nerion::Detail {

/**
 * @brief Control the optional generated tangent stream independently of device selection.
 */
enum class CapturedTangent {
    /**
     * @brief Omit the stream when unused by the material.
     */
    NONE,

    /**
     * @brief Use the linear part of the object and joint transform.
     */
    DIRECTION,

    /**
     * @brief Use the inverse transpose for a shading-frame normal.
     */
    NORMAL
};

/**
 * @brief Select drawable triangles and apply the captured morph pose before skinning.
 * @param draw Immutable geometry, material and deformation inputs.
 * @return Owned mesh or null for a draw without visible triangle surfaces.
 * @throws std::runtime_error If the captured morph cannot be evaluated on the CPU.
 */
[[nodiscard]] std::shared_ptr<const Geometry> ResolveCapturedMesh(const Draw& draw);

/**
 * @brief Append one draw without retaining its temporary deformation buffers.
 * @param scene Destination snapshot owning the draw and output streams.
 * @param drawIndex Stable draw index in the snapshot.
 * @param geometry Resolved local geometry, including any baked morph offsets.
 * @param positions Reusable world-space scratch for the current mesh.
 * @param tangent Transform to apply to generated tangent directions.
 * @param normalUv Normalize the UV tangent with the normal matrix before interpolation.
 * @param precision Directional precision applied after skinning and the normal transform.
 * @param cancelled Optional polling function, checked once per block of vertices or indices.
 * @throws std::length_error For unrepresentable vertex or triangle indices.
 */
void AppendCapturedMesh(
    SceneCapture&                scene,
    std::uint32_t                drawIndex,
    const Geometry&              geometry,
    std::vector<glm::vec4>&      positions,
    CapturedTangent              tangent,
    bool                         normalUv,
    CapturedNormal               precision = CapturedNormal::FLOAT32,
    const std::function<bool()>& cancelled = {});

}  // namespace XOS::Nerion::Detail

#endif

/**
 * @file render.h
 * @brief Scene, animation, loaders, lighting, graph materials and rendering entry points.
 */

#ifndef NXR_NERION_RENDER_RENDER_H
#define NXR_NERION_RENDER_RENDER_H

#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
#include "renderer.h"
#endif
#if !defined(NXR_RENDER_DISABLE_REALTIME)
#if defined(NXR_RENDER_HAS_WEBGPU) || defined(NXR_RENDER_HAS_DAWN)
#include "adapter/backend/webgpu/webgpu-renderer.h"
#endif
#if !defined(NXR_RENDER_HAS_WEBGPU)
#include "isolated.h"
#if !defined(__wasm__)
#include "viewport-renderer.h"
#endif
#endif
#endif
#include "shader/shader-graph.h"
#include "postprocess/post-graph.h"

#include "animation/mixer.h"
#include "asset/model/loader.h"
#include "asset/gltf/gltf-loader.h"
#include "asset/fbx/fbx-loader.h"
#include "asset/obj/obj-loader.h"
#include "renderable/instanced-mesh.h"
#include "scene/camera/orthographic.h"
#include "scene/camera/perspective.h"
#include "scene/camera/physical.h"
#include "scene/cube-texture.h"
#include "scene/ies-profile.h"
#include "scene/light/ambient.h"
#include "scene/light/directional.h"
#include "scene/light/hemisphere.h"
#include "scene/light/point.h"
#include "scene/light/probe.h"
#include "scene/light/rect-area.h"
#include "scene/light/spot.h"
#include "scene/light/sun.h"
#include "scene/primitives.h"
#include "scene/scene.h"

namespace XOS::Nerion {

/**
 * @brief Use the platform presentation surface and its native real-time graphics API.
 */
#if defined(NXR_RENDER_HAS_WEBGPU)
using RealtimeRenderer = WebGpuRenderer;
#elif !defined(NXR_RENDER_DISABLE_REALTIME)
using RealtimeRenderer = Isolated;
#endif

/**
 * @brief Construct an origin camera facing negative Z with positive Y up.
 * @param fov Vertical field of view in degrees.
 * @param aspect Width divided by height.
 * @param nearPlane Positive near distance.
 * @param farPlane Far distance greater than the near distance.
 * @return Unmounted perspective camera using the conventional lens argument order.
 * @throws std::invalid_argument For invalid lens parameters.
 */
[[nodiscard]] inline PerspectiveCamera MakePerspectiveCamera(
    float fov       = 50,
    float aspect    = 1,
    float nearPlane = 0.1f,
    float farPlane  = 2000) {
    return PerspectiveCamera{fov, aspect, nearPlane, farPlane};
}

}

#endif

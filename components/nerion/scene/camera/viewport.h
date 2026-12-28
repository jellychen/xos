/**
 * @file viewport.h
 * @brief A resolved view snapshot for pixel-sized scene primitives and picking.
 */

#ifndef NXR_SCENE_CAMERA_VIEWPORT_H
#define NXR_SCENE_CAMERA_VIEWPORT_H

#include "projection.h"
#include "../../core/vec2.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Copy a mounted camera without retaining a reference to the camera or its mount.
 */
struct CameraViewport {
    /**
     * @brief World eye, aim and roll reference at the time of the query.
     */
    CameraPose pose_;

    /**
     * @brief Left, right, bottom and top bounds including zoom and tile offset.
     */
    std::array<float, 4> bounds_;

    /**
     * @brief Width and height in logical pixels. Zero disables pixel-sized picking.
     */
    Vec2 size_;

    /**
     * @brief Depth limits, LOD zoom and projection kind used by this view.
     */
    float near_;
    float far_;
    float zoom_;
    bool  orthographic_;

    /**
     * @brief Camera visibility mask, independent of the query's layer mask.
     */
    Layers layers_;

    /**
     * @brief Capture view parameters once for all nodes in a query.
     * @param camera Camera defining the projection.
     * @param aspect Full view width divided by height.
     * @param size Optional logical extents before applying the device pixel ratio.
     */
    CameraViewport(const Camera& camera, float aspect, Vec2 size = {})
        : pose_(camera.Pose()),
          bounds_(camera.Bounds(aspect)),
          size_(size),
          near_(camera.NearPlane()),
          far_(camera.FarPlane()),
          zoom_(camera.Zoom()),
          orthographic_(camera.IsOrthographic()),
          layers_(camera.layers_) {
    }
};

}

#endif

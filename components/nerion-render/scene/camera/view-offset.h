/**
 * @file view-offset.h
 * @brief Pixel rectangle within a camera's full projected image.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_VIEW_OFFSET_H
#define NXR_RENDER_SCENE_CAMERA_VIEW_OFFSET_H

namespace XOS::Nerion::Detail {

/**
 * @brief Store the rectangle set by Camera::SetViewOffset using top-left coordinates.
 */
struct CameraViewOffset {
    /**
     * @brief Width and height of the full projected image in pixels.
     */
    double full_width_, full_height_;

    /**
     * @brief Tile origin in the full image. Negative coordinates extend past the image.
     */
    double x_, y_;

    /**
     * @brief Width and height of the tile in pixels.
     */
    double width_, height_;
};

}  // namespace XOS::Nerion::Detail
#endif

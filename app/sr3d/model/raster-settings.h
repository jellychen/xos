/**
 * @file raster-settings.h
 * @brief Retain independent per-document controls for the two raster paths.
 */

#ifndef APP_SR3D_MODEL_RASTER_SETTINGS_H
#define APP_SR3D_MODEL_RASTER_SETTINGS_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Settings shared by the interactive camera and the still-image renderer.
 */
struct RasterSettings {
    /**
     * @brief Editing mode requests inexpensive geometry sampling and optional shadow maps.
     */
    int  msaa_    = 1;
    bool shadows_ = false;

    /**
     * @brief High quality uses one depth sample and independent screen-space effects.
     */
    int  shadow_size_ = 1024;
    bool indirect_    = true;
    bool contact_     = true;
    bool reflections_ = true;

    /**
     * @brief Avoid reconfiguring the GPU for unrelated changes in the inspector.
     */
    bool operator==(const RasterSettings&) const = default;
};

}

#endif

/**
 * @file surface-shading.h
 * @brief Object-local shading choices independent of the editable and printable topology.
 */

#ifndef APP_SR3D_MODEL_SURFACE_SHADING_H
#define APP_SR3D_MODEL_SURFACE_SHADING_H

namespace XOS::Sr3d::Detail {

/** @brief Keep the last angle when switching temporarily to flat shading. */
struct SurfaceShading {
    /** @brief The field, worker and project file use tenths of one degree. */
    static constexpr int kDefault   = 300;
    static constexpr int kMaximum   = 1800;
    bool                 automatic_ = false;
    int                  angle_     = kDefault;

    /** @brief One key for flat shading and one per distinct angle. */
    [[nodiscard]] int Key() const noexcept {
        return automatic_ ? angle_ : -1;
    }

    /** @brief Compare document settings without retaining any evaluation buffers. */
    bool operator==(const SurfaceShading&) const = default;
};

}

#endif

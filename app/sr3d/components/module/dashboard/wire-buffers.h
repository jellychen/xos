/**
 * @file wire-buffers.h
 * @brief Retain the immutable part of the visible edit cage across selection changes.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_WIRE_BUFFERS_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_WIRE_BUFFERS_H

#include <memory>

namespace XOS::Nerion {
class Geometry;
class Object3D;
class Points;
}

namespace XOS::Sr3d::Detail {
class PickMesh;

/**
 * @brief Own one active cage's base buffers. Selection overlays are never cached.
 */
struct WireBuffers {
    /**
     * @brief Weak identity of the polygon index, invalidated by topology replacement.
     */
    std::weak_ptr<PickMesh> source_;

    /**
     * @brief White edge geometry and at most one vertex or face-center buffer.
     */
    std::shared_ptr<const Nerion::Geometry> lines_;
    std::shared_ptr<const Nerion::Geometry> dots_;
    bool                                    face_centers_ = false;

    /**
     * @brief Non-owning links to the current white strokes and markers for zoom updates.
     */
    std::weak_ptr<Nerion::Object3D> strokes_;
    std::weak_ptr<Nerion::Points>   markers_;

    /**
     * @brief Mean edge spacing in scene units for view-dependent density updates.
     */
    float spacing_ = 0;

    /**
     * @brief Update only the base layer, leaving all selected and preview colors intact.
     * @param scale Logical points per scene unit at the camera pivot.
     */
    void SetScale(float scale) const;
};

}

#endif

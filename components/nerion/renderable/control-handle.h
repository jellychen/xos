/**
 * @file control-handle.h
 * @brief Typed operations shared by the editor and scene picking.
 */

#ifndef NXR_RENDERABLE_CONTROL_HANDLE_H
#define NXR_RENDERABLE_CONTROL_HANDLE_H

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Identify the exact operation returned by picking and change events.
 */
enum class ControlHandle : std::uint8_t {
    /**
     * @brief No visible handle at the pointer.
     */
    NONE,

    /**
     * @brief Translate along local X.
     */
    MOVE_X,

    /**
     * @brief Translate along local Y.
     */
    MOVE_Y,

    /**
     * @brief Translate along local Z.
     */
    MOVE_Z,

    /**
     * @brief Translate in the local YZ plane.
     */
    MOVE_YZ,

    /**
     * @brief Translate in the local ZX plane.
     */
    MOVE_ZX,

    /**
     * @brief Translate in the local XY plane.
     */
    MOVE_XY,

    /**
     * @brief Translate parallel to the camera film at the initial pivot depth.
     */
    MOVE_SCREEN,

    /**
     * @brief Turn about local X.
     */
    ROTATE_X,

    /**
     * @brief Turn about local Y.
     */
    ROTATE_Y,

    /**
     * @brief Turn about local Z.
     */
    ROTATE_Z,

    /**
     * @brief Multiply only the X scale.
     */
    SCALE_X,

    /**
     * @brief Multiply only the Y scale.
     */
    SCALE_Y,

    /**
     * @brief Multiply only the Z scale.
     */
    SCALE_Z,

    /**
     * @brief Scale all axes by the same positive factor.
     */
    SCALE_ALL,

    /**
     * @brief Move the first endpoint while keeping the second fixed.
     */
    AXIS_START,

    /**
     * @brief Move the second endpoint while keeping the first fixed.
     */
    AXIS_TARGET,

    /**
     * @brief Translate both endpoints by one common displacement.
     */
    AXIS_LINE,

    /**
     * @brief Constrain a haft to its local positive or negative Z direction.
     */
    HAFT
};

}

#endif

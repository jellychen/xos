/**
 * @file depth-function.h
 * @brief Comparison between an incoming fragment and the stored camera depth.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_DEPTH_FUNCTION_H
#define NXR_RENDER_SCENE_MATERIAL_DEPTH_FUNCTION_H

namespace XOS::Nerion {

/**
 * @brief Choose which camera depth test a fragment must pass.
 * @details With the ordinary camera projection, smaller values are closer to the camera.
 */
enum class DepthFunction {
    /**
     * @brief Reject every fragment.
     */
    NEVER,
    /**
     * @brief Pass fragments closer than the stored depth.
     */
    LESS,
    /**
     * @brief Pass fragments with equal depth.
     */
    EQUAL,
    /**
     * @brief Pass nearer or equal-depth fragments. This is the default.
     */
    LESS_EQUAL,
    /**
     * @brief Pass fragments farther than the stored depth.
     */
    GREATER,
    /**
     * @brief Pass fragments whose depth differs from the stored value.
     */
    NOT_EQUAL,
    /**
     * @brief Pass farther or equal-depth fragments.
     */
    GREATER_EQUAL,
    /**
     * @brief Pass every fragment while keeping enabled depth writes.
     */
    ALWAYS,
};

}  // namespace XOS::Nerion
#endif

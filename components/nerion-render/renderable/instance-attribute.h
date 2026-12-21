/**
 * @file instance-attribute.h
 * @brief Authored custom data indexed by an instance number.
 */

#ifndef NXR_RENDER_RENDERABLE_INSTANCE_ATTRIBUTE_H
#define NXR_RENDER_RENDERABLE_INSTANCE_ATTRIBUTE_H

#include <cstddef>
#include <string>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Borrow custom glTF attributes for application logic through InstanceData.
 */
struct InstanceAttribute {
    /**
     * @brief File-defined semantic, including its leading underscore.
     */
    std::string name_;

    /**
     * @brief Number of contiguous values per instance, from one through sixteen.
     */
    std::size_t components_;

    /**
     * @brief Unpacked values in instance order, with normalized integer data converted to floats.
     */
    std::vector<float> values_;
};

}  // namespace XOS::Nerion
#endif

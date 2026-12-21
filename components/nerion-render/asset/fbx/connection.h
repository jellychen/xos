/**
 * @file connection.h
 * @brief One authored FBX object or property connection.
 */

#ifndef NXR_RENDER_ASSET_FBX_CONNECTION_H
#define NXR_RENDER_ASSET_FBX_CONNECTION_H

#include <cstdint>
#include <string_view>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief A connection endpoint stored in parent or child order.
 */
struct Connection {
    /**
     * @brief Other object in the link. Zero denotes the document root.
     */
    std::int64_t object_;

    /**
     * @brief Property addressed by an OP link, empty for OO links.
     */
    std::string_view property_;
};

}  // namespace XOS::Nerion::Detail::fbx
#endif

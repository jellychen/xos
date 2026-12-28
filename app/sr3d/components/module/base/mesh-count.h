/**
 * @file mesh-count.h
 * @brief Shared mesh statistics for the viewport and document previews.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_MESH_COUNT_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_MESH_COUNT_H

#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief Group digits consistently with the localized catalogs.
 * @param value Vertex or triangle count.
 * @return Formatted integer.
 */
inline std::string MeshCount(std::size_t value) {
    auto result = std::to_string(value);
    for (auto i = result.size(); i > 3; i -= 3) {
        result.insert(i - 3, 1, ',');
    }
    return result;
}
}

#endif

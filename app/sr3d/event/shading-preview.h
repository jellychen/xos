/**
 * @file shading-preview.h
 * @brief Live shading gesture scoped to one dashboard selection.
 */

#ifndef APP_SR3D_EVENT_SHADING_PREVIEW_H
#define APP_SR3D_EVENT_SHADING_PREVIEW_H

#include <optional>

namespace XOS::Sr3d::Detail {

/** @brief No angle restores each selected mesh's own authored value. */
struct ShadingPreview {
    int                active_;
    std::optional<int> angle_;
};

}

#endif

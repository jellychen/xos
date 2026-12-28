/**
 * @file scene-changed.h
 * @brief Document-wide scene notification. No controller, widget or mesh handles.
 */
#ifndef APP_SR3D_EVENT_SCENE_CHANGED_H
#define APP_SR3D_EVENT_SCENE_CHANGED_H
#include "scene-row.h"
#include <vector>
#include "app/sr3d/model/scene-pages.h"

namespace XOS::Sr3d::Detail {
/** @brief Read-only preorder snapshot, including rows behind collapsed folders. */
struct SceneChanged {
    ScenePages<SceneRow> rows_;
    SceneId              active_{};
    bool expanded_{}, editable_{}, selectable_{}, render_{}, animate_{}, environment_{};
    /**
     * @brief Lamp row offsets for consumers that do not need to scan unrelated mesh rows.
     */
    std::vector<std::size_t> light_rows_;
    bool operator==(const SceneChanged&) const = default;
};
}
#endif

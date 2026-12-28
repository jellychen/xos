/**
 * @file scene-row.h
 * @brief Lightweight document metadata independent of mesh storage.
 */
#ifndef APP_SR3D_EVENT_SCENE_ROW_H
#define APP_SR3D_EVENT_SCENE_ROW_H
#include "app/sr3d/model/scene-entry.h"
#include "app/sr3d/model/finish.h"
#include <memory>

namespace XOS::Sr3d::Detail {
/** @brief Display metadata consumed by realized rows and other scene observers. */
struct SceneRow {
    SceneEntry  entry_;
    std::string title_, icon_, material_;
    bool        helper_{}, selected_{}, hidden_{}, locked_{}, excluded_{}, visible_{}, mixed_{};
    /** @brief At least one direct child passes the current filter, even if collapsed. */
    bool        expandable_{};
    int         count_{};
    std::shared_ptr<const Finish> finish_;
    uint32_t                      tint_{};
    bool                          operator==(const SceneRow&) const = default;
};
}
#endif

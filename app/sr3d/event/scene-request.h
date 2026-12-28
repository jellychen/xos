/**
 * @file scene-request.h
 * @brief Stable-ID commands accepted by a document's scene manager.
 */
#ifndef APP_SR3D_EVENT_SCENE_REQUEST_H
#define APP_SR3D_EVENT_SCENE_REQUEST_H
#include "app/sr3d/model/scene-entry.h"
#include <set>

namespace XOS::Sr3d::Detail {
/** @brief Requests carry stable IDs. Zero denotes the collection root. */
struct SceneRequest {
    enum class Kind {
        READ,
        SELECT,
        REVEAL,
        CREATE,
        COPY,
        PASTE,
        GROUP,
        RENAME,
        MOVE,
        REMOVE,
        VISIBILITY,
        LOCK,
        EXPAND
    };
    Kind              kind_ = Kind::READ;
    SceneId           target_{};
    std::set<SceneId> ids_;
    std::string       name_;
    SceneDrop         placement_ = SceneDrop::INSIDE;
};
}
#endif

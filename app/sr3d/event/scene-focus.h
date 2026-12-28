/**
 * @file scene-focus.h
 * @brief One-shot UI request independent of document history.
 */
#ifndef APP_SR3D_EVENT_SCENE_FOCUS_H
#define APP_SR3D_EVENT_SCENE_FOCUS_H
#include "app/sr3d/model/scene-entry.h"

namespace XOS::Sr3d::Detail {
struct SceneFocus {
    SceneId id_{};
    bool    edit_{};
};
}
#endif

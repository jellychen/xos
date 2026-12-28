/**
 * @file scene-clipboard.h
 * @brief Immutable selection snapshot with relative depths and clipboard-local indices.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_AIO_SCENE_CLIPBOARD_H
#define APP_SR3D_COMPONENTS_ACT_AIO_SCENE_CLIPBOARD_H
#include "app/sr3d/event/scene-copy.h"
#include "../../module/base/scene-object.h"
#include "app/sr3d/model/scene-entry.h"
#include "app/sr3d/model/lamp.h"

namespace XOS::Sr3d::Detail {
struct SceneClipboard {
    std::vector<SceneEntry> rows_;
    std::vector<SceneObject> objects_;
    std::vector<Lamp> lamps_;
    std::vector<ModelImport> geometry_;
    std::vector<SavedTransform> poses_;
};
}
#endif

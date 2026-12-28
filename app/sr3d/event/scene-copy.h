/**
 * @file scene-copy.h
 * @brief Synchronous document-local clipboard queries without live renderer nodes.
 */
#ifndef APP_SR3D_EVENT_SCENE_COPY_H
#define APP_SR3D_EVENT_SCENE_COPY_H
#include "app/sr3d/historical/items/transform.h"
#include "app/sr3d/model/loader.h"
#include <functional>

namespace XOS::Sr3d::Detail {
struct ReadSceneCopy {
    int index_;
    std::function<void(ModelImport, SavedTransform)> accept_;
};

struct QueryScenePaste {
    std::function<void()> available_;
};
}
#endif

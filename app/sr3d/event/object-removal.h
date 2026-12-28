/**
 * @file object-removal.h
 * @brief Synchronize document row removal and restoration with a single dashboard.
 */
#ifndef APP_SR3D_EVENT_OBJECT_REMOVAL_H
#define APP_SR3D_EVENT_OBJECT_REMOVAL_H
#include "app/sr3d/model/object-ids.h"
#include <memory>

namespace XOS::Sr3d::Detail {
struct DetachedRoots;

/** @brief Retain the original ordered indices and only the detached dashboard objects. */
struct ObjectRemoval {
    ObjectIds                      indices_;
    std::shared_ptr<DetachedRoots> detached_;
    bool insertion_ = false;
};

/** @brief Delivered synchronously on the window thread before installing the new row list. */
struct ChangeRoots {
    std::shared_ptr<ObjectRemoval> batch_;
    bool                           restore_ = false;
};
}
#endif

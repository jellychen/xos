/**
 * @file read-cage.h
 * @brief Borrow the selected control cage synchronously before launching a worker.
 */
#ifndef APP_SR3D_EVENT_READ_CAGE_H
#define APP_SR3D_EVENT_READ_CAGE_H

#include "app/sr3d/model/project-part.h"
#include <functional>
#include <memory>

namespace XOS::Sr3d::Detail {

/**
 * @brief Borrow the selected control cage synchronously before launching a worker.
 */
struct ReadCage {
    int                                              object_;
    std::function<void(std::shared_ptr<const Cage>)> accept_;
    std::function<void(SavedTransform, glm::mat4)>   pose_;
    bool authored_ = false;
};

}
#endif

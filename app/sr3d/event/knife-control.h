/**
 * @file knife-control.h
 * @brief Synchronous window-local commands for a dashboard knife draft.
 */
#ifndef APP_SR3D_EVENT_KNIFE_CONTROL_H
#define APP_SR3D_EVENT_KNIFE_CONTROL_H

#include "components/turbo-shape/surface/operator/knife/stroke.h"

namespace XOS::Sr3d::Detail {

/** @brief Read the active draft for a worker, or undo one uncommitted point. */
struct KnifeControl {
    TS::Surface::KnifeOps::Stroke* output_ = nullptr;
};

}
#endif

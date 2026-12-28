/**
 * @file light-frame.h
 * @brief Resolve the initial world target once, independently of subsequent camera movement.
 */
#ifndef APP_SR3D_EVENT_LIGHT_FRAME_H
#define APP_SR3D_EVENT_LIGHT_FRAME_H

#include <array>
#include <functional>

namespace XOS::Sr3d::Detail {
/** @brief An immediate query for the selected or visible world bounds. */
struct LightFrame {
    bool                                             all_;
    std::function<void(std::array<float, 3>, float)> receive_;
};
}
#endif

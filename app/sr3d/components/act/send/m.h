/**
 * @file m.h
 * @brief Store local state for the send window.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_SEND_M_H
#define APP_SR3D_COMPONENTS_ACT_SEND_M_H

#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief An independent snapshot retained only while this window is open.
 */
struct SendModel {
    /**
     * @brief The prepared G-code example is selected.
     */
    bool attached_ = true;
    /**
     * @brief Demonstration transfer has finished.
     */
    bool complete_ = false;
};

}

#endif

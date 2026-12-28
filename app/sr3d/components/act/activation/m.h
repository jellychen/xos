/**
 * @file m.h
 * @brief Store local state for the activation window.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_ACTIVATION_M_H
#define APP_SR3D_COMPONENTS_ACT_ACTIVATION_M_H

#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief An independent snapshot retained only while this window is open.
 */
struct ActivationModel {
    /**
     * @brief Transient demonstration code, never stored on disk.
     */
    std::string code_;
    /**
     * @brief The entered code did not match the demo.
     */
    bool invalid_ = false;
    /**
     * @brief The sample action completed.
     */
    bool complete_ = false;
};

}

#endif

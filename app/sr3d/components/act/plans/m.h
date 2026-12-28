/**
 * @file m.h
 * @brief Store local state for the plans window.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_PLANS_M_H
#define APP_SR3D_COMPONENTS_ACT_PLANS_M_H

#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief An independent snapshot retained only while this window is open.
 */
struct PlansModel {
    /**
     * @brief Proposed professional tier label.
     */
    std::string edition_ = "Sr3D Pro";
};

}

#endif

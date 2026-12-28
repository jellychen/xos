/**
 * @file m.h
 * @brief Store local state for the about window.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_ABOUT_M_H
#define APP_SR3D_COMPONENTS_ACT_ABOUT_M_H

#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief An independent snapshot retained only while this window is open.
 */
struct AboutModel {
    /**
     * @brief Design iteration, independent of the installed application version.
     */
    std::string version_ = "Sr3D · 09";
};

}

#endif

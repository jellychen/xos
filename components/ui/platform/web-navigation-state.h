/**
 * @file web-navigation-state.h
 * @brief Portable state and events for embedded browser navigation.
 */

#ifndef NXR_UI_PLATFORM_WEB_NAVIGATION_STATE_H
#define NXR_UI_PLATFORM_WEB_NAVIGATION_STATE_H

#include <string>

namespace XOS::UI {

/**
 * @brief Milestones reported for top-level navigation.
 */
enum class WebNavigationPhase {
    /**
     * @brief The native browser started loading a document.
     */
    STARTED,
    /**
     * @brief The browser completed navigation.
     */
    FINISHED,
    /**
     * @brief Navigation stopped with a native error.
     */
    FAILED,
};

/**
 * @brief Snapshot of the active document and history controls.
 */
struct WebNavigationState {
    /**
     * @brief Current top-level document URL in UTF-8.
     */
    std::string url_;

    /**
     * @brief Current page title in UTF-8.
     */
    std::string title_;

    /**
     * @brief True during top-level navigation.
     */
    bool loading_ = false;

    /**
     * @brief True when history has a previous entry.
     */
    bool can_go_back_ = false;

    /**
     * @brief True when history has a subsequent entry.
     */
    bool can_go_forward_ = false;
};

}

#endif

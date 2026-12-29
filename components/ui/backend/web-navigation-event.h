/**
 * @file web-navigation-event.h
 * @brief Owns the browser location and diagnostic delivered to view event listeners.
 */

#ifndef NXR_UI_BACKEND_WEB_NAVIGATION_EVENT_H
#define NXR_UI_BACKEND_WEB_NAVIGATION_EVENT_H

#include <string>

namespace XOS::UI {

/**
 * @brief Navigation state and page information delivered to a browser listener.
 */
struct WebNavigationEvent {
    /**
     * @brief Top-level URL reported by the native browser, if available.
     */
    std::string url_;

    /**
     * @brief Native diagnostic for failed navigation, empty for other phases.
     */
    std::string error_;
};

}

#endif

/**
 * @file web-navigation-delegate.h
 * @brief Defines the application-side protocol for WebView navigation.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_WEB_NAVIGATION_DELEGATE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_WEB_NAVIGATION_DELEGATE_H

#include "../../../backend/web-navigation-state.h"

#include <string_view>

namespace XOS::UI {

class WebView;

/**
 * @brief Controls top-level web navigation and observes its result on the UI thread.
 */
class WebNavigationDelegate {
public:

    /**
     * @brief Release the application-side delegate.
     */
    virtual ~WebNavigationDelegate() = default;

    /**
     * @brief Decide whether a top-level request may proceed, including redirects.
     * @param view Browser requesting the navigation.
     * @param url Borrowed UTF-8 destination for the duration of the decision.
     * @return True to allow the request.
     */
    virtual bool ShouldNavigate(WebView& view, std::string_view url) {
        static_cast<void>(view);
        static_cast<void>(url);
        return true;
    }

    /**
     * @brief Receive a top-level navigation milestone on the UI thread.
     * @param view Browser that produced the milestone.
     * @param phase Navigation lifecycle phase.
     * @param url Borrowed UTF-8 URL when it is available.
     * @param error Borrowed native error description on failure, empty otherwise.
     */
    virtual void OnNavigation(
        WebView&           view,
        WebNavigationPhase phase,
        std::string_view   url,
        std::string_view   error) {
        static_cast<void>(view);
        static_cast<void>(phase);
        static_cast<void>(url);
        static_cast<void>(error);
    }
};

}

#endif

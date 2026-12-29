/**
 * @file notification.h
 * @brief Deliver passive application notifications with a window-local fallback.
 */

#ifndef XOS_UI_VIEW_X_NOTIFICATION_H
#define XOS_UI_VIEW_X_NOTIFICATION_H

#include "toast.h"

namespace XOS::UI {

/**
 * @brief Deliver a passive banner to the desktop, keeping interactive cards in the application.
 */
class Notification final {
public:

    /**
     * @brief Mechanism chosen to present a notification.
     */
    enum class Delivery {
        /**
         * @brief System delivery for the notification.
         */
        SYSTEM,

        /**
         * @brief In app delivery for the notification.
         */
        IN_APP,

        /**
         * @brief Unavailable delivery for the notification.
         */
        UNAVAILABLE
    };
    using Completion = std::function<void(Delivery)>;

    /**
     * @brief Never prompts for OS permission. Completion runs once on the UI thread.
     * @param owner Owner associated with the operation.
     * @param options Configuration for this request.
     * @param done Done.
     * @param appId Application identity used by the platform.
     */
    static void
    Show(Element& owner, ToastOptions options, Completion done = {}, std::string appId = {});
};

namespace Detail {
/**
 * @brief Submit a native notification and report whether delivery was accepted.
 * @param options Configuration for this request.
 * @param appId Application identity used by the platform.
 * @param complete Completion callback for the operation.
 */
void PostDesktopNotification(
    const ToastOptions&       options,
    std::string               appId,
    std::function<void(bool)> complete);
}

}

#endif  // XOS_UI_VIEW_X_NOTIFICATION_H

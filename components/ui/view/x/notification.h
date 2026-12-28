#pragma once

#include "toast.h"

namespace XOS::UI {

/** Deliver a passive banner to the desktop, keeping interactive cards in the application. */
class Notification final {
public:

    enum class Delivery {
        SYSTEM,
        IN_APP,
        UNAVAILABLE
    };
    using Completion = std::function<void(Delivery)>;

    /** Never prompts for OS permission. Completion runs once on the UI thread. */
    static void
    Show(Element& owner, ToastOptions options, Completion done = {}, std::string appId = {});
};

namespace Detail {
void PostDesktopNotification(
    const ToastOptions&       options,
    std::string               appId,
    std::function<void(bool)> complete);
}

}

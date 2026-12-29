/**
 * @file notification.cc
 * @brief Deliver passive application notifications with a window-local fallback.
 */

#include "notification.h"

#include "../base/element-host.h"

namespace XOS::UI {

/**
 * @brief Never prompts for OS permission. Completion runs once on the UI thread.
 * @param owner Owner associated with the operation.
 * @param options Configuration for this request.
 * @param done Done.
 * @param appId Application identity used by the platform.
 */
void Notification::Show(Element& owner, ToastOptions options, Completion done, std::string appId) {
    const auto host = owner.GetElementHost();
    if (!host || host->GetWindow()->IsClosed() || options.title_.empty()) {
        if (done) {
            done(Delivery::UNAVAILABLE);
        }
        return;
    }

    /*
     * Keep actions, progress, custom lifetime and metadata under application control.
     */
    const bool interactive = options.progress_ || !options.action_.empty() ||
                             !options.secondary_.empty() || options.duration_ ||
                             !options.meta_.empty();
    if (interactive) {
        const auto local = Toast::Show(owner, std::move(options));
        if (done) {
            done(local ? Delivery::IN_APP : Delivery::UNAVAILABLE);
        }
        return;
    }
    const auto request = std::make_shared<const ToastOptions>(std::move(options));
    auto complete = [weak = std::weak_ptr(host), request, done = std::move(done)](bool posted) {
        auto delivery = Delivery::UNAVAILABLE;
        if (posted) {
            delivery = Delivery::SYSTEM;
        } else if (const auto current = weak.lock()) {
            if (const auto root = current->GetRoot(); root && Toast::Show(*root, *request)) {
                delivery = Delivery::IN_APP;
            }
        }
        if (done) {
            done(delivery);
        }
    };
    Detail::PostDesktopNotification(*request, std::move(appId), std::move(complete));
}

}

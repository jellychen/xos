/**
 * @file win32-notification.cc
 * @brief Publish Windows toast notifications and report native delivery failures.
 */

#if !defined(XOS_UI_DISABLE_VIEW_NOTIFICATION)

#include "../../../view/x/notification.h"

#if defined(_MSC_VER) && __has_include(<winrt/Windows.UI.Notifications.h>)
#define XOS_UI_WINDOWS_TOAST 1
#include <windows.h>
#include <roapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>
#endif

namespace XOS::UI::Detail {

/**
 * @brief Submit a native notification and report whether delivery was accepted.
 * @param options Configuration for this request.
 * @param appId Application identity used by the platform.
 * @param complete Completion callback for the operation.
 */
void PostDesktopNotification(
    const ToastOptions&       options,
    std::string               appId,
    std::function<void(bool)> complete) {
    bool posted = false;
#if defined(XOS_UI_WINDOWS_TOAST)
    using namespace winrt::Windows::UI::Notifications;
    const HRESULT apartment = RoInitialize(RO_INIT_SINGLETHREADED);
    if (SUCCEEDED(apartment)) {
        try {
            auto notifier =
                appId.empty()
                    ? ToastNotificationManager::CreateToastNotifier()
                    : ToastNotificationManager::CreateToastNotifier(winrt::to_hstring(appId));
            if (notifier.Setting() == NotificationSetting::Enabled) {
                auto xml =
                    ToastNotificationManager::GetTemplateContent(ToastTemplateType::ToastText02);
                auto fields = xml.GetElementsByTagName(L"text");
                fields.Item(0).AppendChild(xml.CreateTextNode(winrt::to_hstring(options.title_)));
                fields.Item(1).AppendChild(xml.CreateTextNode(winrt::to_hstring(options.message_)));
                notifier.Show(ToastNotification(xml));
                posted = true;
            }
        } catch (const winrt::hresult_error&) {
            /*
             * Missing app identity or unavailable shell. Continue in the current window.
             */
        }
        RoUninitialize();
    }
#endif
    complete(posted);
}

}

#endif

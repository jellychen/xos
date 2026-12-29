/**
 * @file linux-notification.cc
 * @brief Deliver a desktop notification over the Linux session bus.
 */

#if !defined(XOS_UI_DISABLE_VIEW_NOTIFICATION)

#include "../../../view/x/notification.h"

#if defined(NXR_UI_LINUX_GIO)
#include <gio/gio.h>
#endif

namespace XOS::UI::Detail {

#if defined(NXR_UI_LINUX_GIO)
namespace {

/**
 * @brief State retained while a desktop notification awaits its asynchronous reply.
 */
struct Pending {
    /**
     * @brief Application name reported to the notification service.
     */
    std::string app_;

    /**
     * @brief Display title presented to the user.
     */
    std::string title_;

    /**
     * @brief UTF-8 content shown below the notification summary.
     */
    std::string body_;

    /**
     * @brief Completion routine retained until the D-Bus response arrives.
     */
    std::function<void(bool)> done_;
};

/**
 * @brief Complete the pending desktop notification request.
 * @param source Source of the operation.
 * @param result Receives the result of the operation.
 * @param data Data supplied by the caller.
 */
void OnReply(GObject* source, GAsyncResult* result, gpointer data) {
    const std::unique_ptr<Pending> pending(static_cast<Pending*>(data));
    GVariant*  reply  = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
    const bool posted = reply != nullptr;
    if (reply) {
        g_variant_unref(reply);
    }
    pending->done_(posted);
}

/**
 * @brief Handle the notification service response on the session bus.
 * @param result Receives the result of the operation.
 * @param data Data supplied by the caller.
 */
void OnBus(GObject*, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Pending> pending(static_cast<Pending*>(data));
    auto*                    bus = g_bus_get_finish(result, nullptr);
    if (!bus) {
        return pending->done_(false);
    }
    auto* body = g_markup_escape_text(pending->body_.c_str(), -1);
    auto* args = g_variant_new(
        "(susssasa{sv}i)",
        pending->app_.c_str(),
        0u,
        "",
        pending->title_.c_str(),
        body,
        nullptr,
        nullptr,
        -1);
    g_free(body);
    g_dbus_connection_call(
        bus,
        "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications",
        "Notify",
        args,
        G_VARIANT_TYPE("(u)"),
        G_DBUS_CALL_FLAGS_NONE,
        3000,
        nullptr,
        OnReply,
        pending.release());
    g_object_unref(bus);
}

}
#endif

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
#if defined(NXR_UI_LINUX_GIO)
    if (appId.empty()) {
        appId = g_get_application_name() ? g_get_application_name() : "XOS";
    }
    if (!g_utf8_validate(appId.c_str(), -1, nullptr) ||
        !g_utf8_validate(options.title_.c_str(), -1, nullptr) ||
        !g_utf8_validate(options.message_.c_str(), -1, nullptr)) {
        return complete(false);
    }
    g_bus_get(
        G_BUS_TYPE_SESSION,
        nullptr,
        OnBus,
        new Pending{std::move(appId), options.title_, options.message_, std::move(complete)});
#else
    complete(false);
#endif
}

}

#endif

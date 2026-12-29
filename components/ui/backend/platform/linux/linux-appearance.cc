/**
 * @file linux-appearance.cc
 * @brief Resolves Linux appearance using asynchronous desktop portal queries.
 */

#include "linux-appearance.h"

#if defined(NXR_UI_LINUX_GIO)
#include "../../window.h"

#include <gio/gio.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#endif

namespace XOS::UI::Detail {

#if defined(NXR_UI_LINUX_GIO)
namespace {

constexpr char                            kPortal[]         = "org.freedesktop.portal.Desktop";
constexpr char                            kPath[]           = "/org/freedesktop/portal/desktop";
constexpr char                            kSettings[]       = "org.freedesktop.portal.Settings";
constexpr char                            kAppearance[]     = "org.freedesktop.appearance";
constexpr char                            kSettingChanged[] = "SettingChanged";
constexpr char                            kReadAll[]        = "ReadAll";
constexpr std::array<std::string_view, 4> kKeys{
    "color-scheme",
    "contrast",
    "accent-color",
    "reduced-motion"};

using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;

}

/**
 * @brief Owns the session bus subscription and caches the effective appearance.
 */
struct LinuxAppearance::State : std::enable_shared_from_this<State> {
    /**
     * @brief Release the portal subscription before dropping the bus reference.
     */
    ~State() {
        if (subscription_) {
            g_dbus_connection_signal_unsubscribe(bus_, subscription_);
        }
        if (bus_) {
            g_object_unref(bus_);
        }
    }

    /**
     * @brief Start a nonblocking connection on the integrated GLib main context.
     */
    void Start() {
        g_bus_get(G_BUS_TYPE_SESSION, nullptr, OnBus, new std::weak_ptr(weak_from_this()));
    }

    /**
     * @brief Read initial preferences and subscribe before any initial response can arrive.
     * @param source Unused GIO source object.
     * @param result Completed connection request.
     * @param data Owned weak state passed to GIO.
     */
    static void OnBus(GObject* source, GAsyncResult* result, gpointer data) {
        static_cast<void>(source);
        const std::unique_ptr<std::weak_ptr<State>> pending(
            static_cast<std::weak_ptr<State>*>(data));
        auto* bus = g_bus_get_finish(result, nullptr);
        if (!bus) {
            return;
        }
        const auto state = pending->lock();
        if (!state) {
            g_object_unref(bus);
            return;
        }
        state->bus_          = bus;
        state->subscription_ = g_dbus_connection_signal_subscribe(
            bus,
            kPortal,
            kSettings,
            kSettingChanged,
            kPath,
            kAppearance,
            G_DBUS_SIGNAL_FLAGS_NONE,
            OnChanged,
            new std::weak_ptr(*pending),
            [](gpointer value) { delete static_cast<std::weak_ptr<State>*>(value); });
        const char* namespaces[]{kAppearance, nullptr};
        g_dbus_connection_call(
            bus,
            kPortal,
            kPath,
            kSettings,
            kReadAll,
            g_variant_new("(^as)", namespaces),
            G_VARIANT_TYPE("(a{sa{sv}})"),
            G_DBUS_CALL_FLAGS_NONE,
            3000,
            nullptr,
            OnRead,
            new std::weak_ptr(*pending));
    }

    /**
     * @brief Apply the initial snapshot without overwriting newer signals.
     * @param source Session bus holding the reply.
     * @param result Completed portal request.
     * @param data Owned weak state passed to GIO.
     */
    static void OnRead(GObject* source, GAsyncResult* result, gpointer data) {
        const std::unique_ptr<std::weak_ptr<State>> pending(
            static_cast<std::weak_ptr<State>*>(data));
        const Variant reply(
            g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr),
            g_variant_unref);
        const auto state = pending->lock();
        if (!state || !reply) {
            return;
        }
        const Variant groups(g_variant_get_child_value(reply.get(), 0), g_variant_unref);
        const Variant values(
            g_variant_lookup_value(groups.get(), kAppearance, G_VARIANT_TYPE_VARDICT),
            g_variant_unref);
        if (!values) {
            return;
        }
        const auto before = state->appearance_;
        for (std::size_t index = 0; index < kKeys.size(); ++index) {
            if (!state->updated_[index]) {
                const Variant value(
                    g_variant_lookup_value(values.get(), kKeys[index].data(), nullptr),
                    g_variant_unref);
                if (value) {
                    state->Apply(index, value.get());
                }
            }
        }
        state->Publish(before);
    }

    /**
     * @brief Resolve a setting from the live desktop.
     * @param bus Unused connection that received the signal.
     * @param sender Unused portal bus name.
     * @param path Unused portal object path.
     * @param interface Unused Settings interface name.
     * @param signal Unused signal name.
     * @param arguments Namespace, key and variant value.
     * @param data Borrowed weak subscription state.
     */
    static void OnChanged(
        GDBusConnection* bus,
        const gchar*     sender,
        const gchar*     path,
        const gchar*     interface,
        const gchar*     signal,
        GVariant*        arguments,
        gpointer         data) {
        static_cast<void>(bus);
        static_cast<void>(sender);
        static_cast<void>(path);
        static_cast<void>(interface);
        static_cast<void>(signal);
        const auto state = static_cast<std::weak_ptr<State>*>(data)->lock();
        if (!state || !g_variant_is_of_type(arguments, G_VARIANT_TYPE("(ssv)"))) {
            return;
        }
        const char* name = nullptr;
        const char* key  = nullptr;
        GVariant*   raw  = nullptr;
        g_variant_get(arguments, "(&s&sv)", &name, &key, &raw);
        const Variant value(raw, g_variant_unref);
        const auto    found = std::find(kKeys.begin(), kKeys.end(), key);
        if (std::string_view(name) == kAppearance && found != kKeys.end()) {
            const auto index       = static_cast<std::size_t>(found - kKeys.begin());
            const auto before      = state->appearance_;
            state->updated_[index] = true;
            state->Apply(index, value.get());
            state->Publish(before);
        }
    }

    /**
     * @brief Decode one portal setting, ignoring unexpected wire types.
     * @param index Setting identifier in the portal query.
     * @param value Borrowed unboxed setting value.
     */
    void Apply(std::size_t index, GVariant* value) {
        if (index == 2 && g_variant_is_of_type(value, G_VARIANT_TYPE("(ddd)"))) {
            double red, green, blue;
            g_variant_get(value, "(ddd)", &red, &green, &blue);
            const auto valid = [](double channel) { return channel >= 0 && channel <= 1; };
            if (valid(red) && valid(green) && valid(blue)) {
                appearance_.accent_ = SkColorSetRGB(
                    std::lround(red * 255), std::lround(green * 255), std::lround(blue * 255));
            } else {
                appearance_.accent_ = WindowAppearance{}.accent_;
            }
        } else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
            const bool selected = g_variant_get_uint32(value) == 1;
            switch (index) {
            case 0: appearance_.dark_ = selected; break;
            case 1: appearance_.increased_contrast_ = selected; break;
            case 3: appearance_.reduced_motion_ = selected; break;
            }
        }
    }

    /**
     * @brief Deliver one coherent update to the surviving window observers.
     * @param before Snapshot before the portal update.
     */
    void Publish(WindowAppearance before) {
        if (before == appearance_) {
            return;
        }
        std::erase_if(windows_, [](const auto& window) { return window.expired(); });

        /*
         * Callbacks can open or close other windows.
         */
        const auto windows = windows_;
        for (const auto& entry : windows) {
            if (const auto window = entry.lock()) {
                window->SetNativeAppearance(appearance_);
            }
        }
    }

    /**
     * @brief Native session bus reference retained for the subscription.
     */
    GDBusConnection* bus_ = nullptr;

    /**
     * @brief Nonzero signal subscription identifier.
     */
    guint subscription_ = 0;

    /**
     * @brief Latest preferences provided by the desktop.
     */
    WindowAppearance appearance_;

    /**
     * @brief Keys changed by a signal while the initial snapshot was in flight.
     */
    std::array<bool, kKeys.size()> updated_{};

    /**
     * @brief Windows eligible to receive the next change.
     */
    std::vector<std::weak_ptr<Window>> windows_;
};
#endif

/**
 * @brief Attach the window and start the portal handshake if needed.
 * @param window Live native window on this connection.
 */
void LinuxAppearance::Watch(const std::shared_ptr<Window>& window) {
#if defined(NXR_UI_LINUX_GIO)
    if (!state_) {
        state_ = std::make_shared<State>();
        state_->Start();
    }
    std::erase_if(state_->windows_, [](const auto& entry) { return entry.expired(); });
    state_->windows_.push_back(window);
    window->SetNativeAppearance(state_->appearance_);
#else
    static_cast<void>(window);
#endif
}

}

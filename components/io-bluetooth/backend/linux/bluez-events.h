/**
 * @file bluez-events.h
 * @brief Declares the signal receiver for one BlueZ D-Bus connection.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_LINUX_BLUEZ_EVENTS_H
#define XOS_IO_BLUETOOTH_BACKEND_LINUX_BLUEZ_EVENTS_H

#include "../notification-queue.h"

#include <gio/gio.h>

#include <map>
#include <set>
#include <string>
#include <thread>
#include <utility>

namespace XOS::Bluetooth::Detail {

/**
 * @brief Collects scan observations, peer loss and characteristic updates on a GLib context.
 */
class BluezEvents {
public:

    /**
     * @brief Registers BlueZ event handlers and starts servicing their context.
     * @param connection Private D-Bus connection retained by the caller until destruction.
     * @param notifications Queue receiving characteristic updates.
     */
    BluezEvents(
        GDBusConnection*                          connection,
        const std::shared_ptr<NotificationQueue>& notifications);

    /**
     * @brief Joins the event thread before releasing handlers and their context.
     */
    ~BluezEvents();

    /**
     * @brief Starts collecting observations for the specified adapter path.
     * @param adapter Object path of the active LE adapter.
     */
    void BeginScan(const std::string& adapter);

    /**
     * @brief Collects observed object IDs and stops accepting observations.
     * @return Device paths seen on the selected adapter.
     */
    [[nodiscard]] std::set<std::string> EndScan();

    /**
     * @brief Associates the incoming notification stream with a newly connected peer.
     * @param peer Object path of the peer or an empty string to clear the connection.
     */
    void SetPeer(const std::string& peer);

    /**
     * @brief Tests whether the peer has disconnected since it was registered.
     * @return Whether the tracked connection is still active.
     */
    [[nodiscard]] bool HasPeer() const;

    /**
     * @brief Records a native subscription for routing value changes.
     * @param path BlueZ characteristic object path.
     * @param service Canonical service UUID.
     * @param characteristic Canonical characteristic UUID.
     */
    void AddSubscription(
        const std::string& path,
        std::string_view   service,
        std::string_view   characteristic);

    /**
     * @brief Stops accepting value updates for one attribute.
     * @param path BlueZ characteristic object path.
     */
    void RemoveSubscription(const std::string& path);

    /**
     * @brief Checks whether the attribute is subscribed by this session.
     * @param path BlueZ characteristic object path.
     * @return Whether updates are enabled for this session.
     */
    [[nodiscard]] bool HasSubscription(const std::string& path) const;

private:

    /**
     * @brief Handles D-Bus property, object and BlueZ owner changes.
     * @param connection Bus connection delivering the signal.
     * @param sender Unique bus identity of the signal origin.
     * @param path Object path emitting the signal.
     * @param interface Signal's D-Bus interface.
     * @param signal D-Bus member name.
     * @param parameters Borrowed signal payload.
     * @param context Active BluezEvents instance.
     */
    static void Signal(
        GDBusConnection* connection,
        const char*      sender,
        const char*      path,
        const char*      interface,
        const char*      signal,
        GVariant*        parameters,
        gpointer         context) noexcept;

    /**
     * @brief Applies a parsed BlueZ event under the state lock.
     * @param path Native object path that sent the message.
     * @param signal Signal member name.
     * @param parameters Borrowed signal payload.
     */
    void HandleSignal(std::string_view path, std::string_view signal, GVariant* parameters);

    /**
     * @brief Adds an advertisement-related device event to the active scan.
     * @param path Device object path to record.
     */
    void Observe(std::string_view path);

    /**
     * @brief Clears the active peer and subscriptions while holding the mutex.
     */
    void ClearPeer();

    /**
     * @brief Bus connection borrowed from the owning backend.
     */
    GDBusConnection* connection_;
    /**
     * @brief Context and loop used only for this subscription set.
     */
    GMainContext* context_;
    GMainLoop*    loop_;
    /**
     * @brief Subscription IDs used to unregister from the live connection.
     */
    guint changed_id_;
    guint added_id_;
    guint removed_id_;
    guint owner_id_;
    /**
     * @brief Main loop worker joined before the callbacks' user data is destroyed.
     */
    std::jthread worker_;
    /**
     * @brief Synchronizes the active scan, peer and subscription state.
     */
    mutable std::mutex mutex_;
    /**
     * @brief Adapter path filter and matching device paths seen in this scan window.
     */
    std::string           scan_prefix_;
    std::set<std::string> seen_;
    /**
     * @brief Active peer path and mapping from characteristic path to its UUID pair.
     */
    std::string                                                             peer_;
    std::map<std::string, std::pair<std::string, std::string>, std::less<>> subscriptions_;
    /**
     * @brief Owned sink for notification and disconnect events.
     */
    std::shared_ptr<NotificationQueue> notifications_;
};

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_LINUX_BLUEZ_EVENTS_H

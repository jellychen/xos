/**
 * @file wayland-clipboard.h
 * @brief Manages Wayland clipboard offers and nonblocking transfer descriptors.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_WAYLAND_WAYLAND_CLIPBOARD_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_WAYLAND_WAYLAND_CLIPBOARD_H

#include "../../../clipboard.h"

#include <wayland-client.h>

#include <chrono>
#include <map>
#include <memory>
#include <poll.h>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Implements plain-text Wayland clipboard ownership on the application UI loop.
 */
class WaylandClipboard final {
public:

    /**
     * @brief Release all Wayland proxies and in-flight data descriptors.
     */
    ~WaylandClipboard();

    /**
     * @brief Bind the clipboard protocol when advertised by the compositor.
     * @param registry Registry advertising the manager.
     * @param id Registry name of the manager.
     * @param version Protocol version available on the compositor.
     */
    void Bind(wl_registry* registry, std::uint32_t id, std::uint32_t version);

    /**
     * @brief Release protocol state when the manager disappears.
     * @param id Removed global name.
     */
    void Remove(std::uint32_t id);

    /**
     * @brief Associate the data device with the connection's selected seat.
     * @param seat Borrowed seat or null to remove it.
     */
    void SetSeat(wl_seat* seat);

    /**
     * @brief Record the latest input press serial before dispatching its application callback.
     * @param serial Compositor-issued key or pointer press serial.
     */
    void SetSerial(std::uint32_t serial) noexcept;

    /**
     * @brief Publish text using the current seat's most recent input serial.
     * @param text UTF-16 text to encode and retain.
     * @return True if the compositor was sent a selection request.
     */
    [[nodiscard]] bool SetText(std::u16string_view text);

    /**
     * @brief Open an asynchronous pipe to the current clipboard selection.
     * @param callback Completion callback for an accepted transfer.
     * @return True when accepted, including immediate missing-selection results.
     */
    [[nodiscard]] bool RequestText(ClipboardTextCallback callback);

    /**
     * @brief Add pending transfers to the desktop connection's poll batch.
     * @param descriptors Poll descriptors to append to.
     * @param timeout Idle time to restrict to the earliest clipboard deadline.
     */
    void Prepare(std::vector<pollfd>& descriptors, std::chrono::milliseconds& timeout) const;

    /**
     * @brief Advance ready clipboard reads and writes and expire stalled transfers.
     * @param descriptors Clipboard descriptors returned by poll.
     */
    void Process(std::span<const pollfd> descriptors);

private:

    /**
     * @brief One nonblocking read or write in progress.
     */
    struct Transfer {
        /**
         * @brief Read completion, empty for outgoing clipboard bytes.
         */
        ClipboardTextCallback callback_;

        /**
         * @brief Bytes received from an incoming selection owner.
         */
        std::string incoming_;

        /**
         * @brief Immutable content retained by an outgoing transfer.
         */
        std::shared_ptr<const std::string> outgoing_;

        /**
         * @brief Number of outgoing bytes already written.
         */
        std::size_t offset_ = 0;

        /**
         * @brief Deadline for the next readable or writable event.
         */
        std::chrono::steady_clock::time_point deadline_;
    };

    /**
     * @brief Create a data device after both seat and manager are available.
     */
    void BindSeat();

    /**
     * @brief Drop the current seat's protocol objects and transfers.
     * @param notify True to deliver failure to pending readers.
     */
    void Reset(bool notify);

    /**
     * @brief Dispose of a native clipboard or drag offer.
     * @param offer Proxy to remove if present.
     */
    void DestroyOffer(wl_data_offer* offer) noexcept;

    /**
     * @brief Close and retire a completed clipboard descriptor.
     * @param descriptor Native file descriptor.
     * @param success True when the entire transfer completed.
     */
    void Finish(int descriptor, bool success);

    /**
     * @brief Borrowed keyboard and pointer seat.
     */
    wl_seat* seat_ = nullptr;

    /**
     * @brief Owned data-device manager proxy.
     */
    wl_data_device_manager* manager_ = nullptr;

    /**
     * @brief Global identity of the bound data-device manager.
     */
    std::uint32_t manager_id_ = 0;

    /**
     * @brief Owned data device for the active seat.
     */
    wl_data_device* device_ = nullptr;

    /**
     * @brief Offer representing the current native clipboard selection.
     */
    wl_data_offer* selection_ = nullptr;

    /**
     * @brief Active foreign drag offer, retained until the compositor ends the drag.
     */
    wl_data_offer* drag_ = nullptr;

    /**
     * @brief Locally owned clipboard source announced to the compositor.
     */
    wl_data_source* source_ = nullptr;

    /**
     * @brief UTF-8 representation retained while the local source is active.
     */
    std::shared_ptr<const std::string> text_;

    /**
     * @brief Latest known input serial that may authorize setting the clipboard selection.
     */
    std::uint32_t serial_ = 0;

    /**
     * @brief Data offers and the preferred accepted MIME type for each proxy.
     */
    std::map<wl_data_offer*, const char*> offers_;

    /**
     * @brief Active read and write descriptors with their bounded transfer state.
     */
    std::map<int, Transfer> transfers_;
};

}

#endif

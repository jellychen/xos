/**
 * @file wayland-clipboard.h
 * @brief Manages Wayland clipboard offers and nonblocking transfer descriptors.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_WAYLAND_CLIPBOARD_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_WAYLAND_CLIPBOARD_H

#include "backend/clipboard.h"
#include "backend/file-drop-event.h"
#include "backend/window.h"

#include <wayland-client.h>

#include <chrono>
#include <map>
#include <memory>
#include <poll.h>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::UI {
class Window;
}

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
     * @brief Bind the optional manager for carrying a native window.
     * @param registry Display registry.
     * @param id Advertised global name.
     */
    void BindDragManager(wl_registry* registry, std::uint32_t id);

    /**
     * @brief Check for both drag completion events and window attachment.
     * @return True when the current seat can move a native window during a drag.
     */
    [[nodiscard]] bool CanCarryWindow() const noexcept;

    /**
     * @brief Start a local drag without changing the clipboard selection.
     * @param origin Pressed surface.
     * @param serial Primary press serial.
     * @param toplevel Optional window that should move with the pointer.
     * @param grip Pointer offset in that window.
     * @param handler Receiver for target previews and completion.
     * @return True if the compositor took over the pointer.
     */
    [[nodiscard]] bool BeginDrag(
        wl_surface* origin, std::uint32_t serial, wl_proxy* toplevel, SkPoint grip,
        Window::SurfaceDragHandler handler);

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
     * @brief Offered text and local file MIME types for a native data source.
     */
    struct Offer {
        /**
         * @brief Preferred clipboard text MIME type, when available.
         */
        const char* text_ = nullptr;

        /**
         * @brief True when the source offers a file URI list.
         */
        bool files_ = false;

        /**
         * @brief Current action negotiated by data-device protocol v3.
         */
        std::uint32_t action_ = WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
    };

    /**
     * @brief One nonblocking read or write in progress.
     */
    struct Transfer {
        /**
         * @brief Read completion, empty for outgoing clipboard bytes.
         */
        ClipboardTextCallback callback_;

        /**
         * @brief Retained Wayland offer for an active file drop transfer.
         */
        wl_data_offer* drop_ = nullptr;

        /**
         * @brief Weak owning window to revalidate once the asynchronous drop completes.
         */
        std::weak_ptr<Window> drop_window_;

        /**
         * @brief Logical position captured when the native user released the drag.
         */
        SkPoint drop_point_ = SkPoint::Make(0, 0);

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
     * @brief Request offered bytes over the same bounded nonblocking read path as the clipboard.
     * @param offer Active native source.
     * @param format MIME type selected by the receiver.
     * @param transfer Completion and ownership information.
     * @return True if the receive request was queued.
     */
    bool BeginRead(wl_data_offer* offer, const char* format, Transfer transfer);

    /**
     * @brief Update which component may receive the current file drag.
     * @param position Logical point from the compositor.
     */
    void MoveDrag(SkPoint position);

    /**
     * @brief Start reading file paths after the compositor delivers the drop.
     */
    void DropFiles();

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
     * @brief Local drag state is separate from the text selection and foreign file offers.
     * @details The display owns the manager. A drag role must retire before its source.
     */
    wl_proxy*                  drag_manager_ = nullptr;
    std::uint32_t              drag_manager_id_ = 0;
    wl_proxy*                  drag_role_ = nullptr;
    wl_data_source*            local_source_ = nullptr;
    Window::SurfaceDragHandler local_handler_;

    /**
     * @brief End a compositor-owned transfer once, even if cancellation follows release.
     * @param phase Physical release or cancellation.
     */
    void FinishDrag(Window::SurfaceDragPhase phase);

    /**
     * @brief Offer representing the current native clipboard selection.
     */
    wl_data_offer* selection_ = nullptr;

    /**
     * @brief Active foreign drag offer, retained until the compositor ends the drag.
     */
    wl_data_offer* drag_ = nullptr;

    /**
     * @brief Window underneath the current compositor drag.
     */
    std::weak_ptr<Window> drag_window_;

    /**
     * @brief Latest drag location in the receiving window.
     */
    SkPoint drag_point_ = SkPoint::Make(0, 0);

    /**
     * @brief Enter serial used for subsequent MIME acceptance requests.
     */
    std::uint32_t drag_serial_ = 0;

    /**
     * @brief Last acceptance sent to the source for the active offer.
     */
    std::optional<bool> drag_accepted_;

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
    std::map<wl_data_offer*, Offer> offers_;

    /**
     * @brief Active read and write descriptors with their bounded transfer state.
     */
    std::map<int, Transfer> transfers_;
};

}

#endif

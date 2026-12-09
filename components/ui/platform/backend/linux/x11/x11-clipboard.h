/**
 * @file x11-clipboard.h
 * @brief Integrates the X11 clipboard selection with the desktop event pump.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_X11_X11_CLIPBOARD_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_X11_X11_CLIPBOARD_H

#include "platform/clipboard.h"

#include <X11/Xlib.h>
#include <xcb/xcb.h>

#include <array>
#include <chrono>
#include <string_view>

namespace XOS::UI::Detail {

class X11Connection;

/**
 * @brief Owns the CLIPBOARD selection and receives ordinary or INCR text replies.
 */
class X11Clipboard final {
public:

    /**
     * @brief Allocate selection atoms and a hidden owner window.
     * @param backend Borrowed connection, valid for the lifetime of this adapter.
     */
    explicit X11Clipboard(X11Connection& backend);

    /**
     * @brief Drop pending transfers and release the selection owner.
     */
    ~X11Clipboard();

    /**
     * @brief Claim the clipboard selection and retain its UTF-8 representation.
     * @param text Portable valid clipboard text.
     * @return True when the X server grants ownership.
     */
    [[nodiscard]] bool SetText(std::u16string_view text);

    /**
     * @brief Convert the current clipboard selection using a fresh requestor window.
     * @param callback Called with a completed or unavailable native selection.
     * @return True if accepted, including an immediate missing-selection result.
     */
    [[nodiscard]] bool RequestText(ClipboardTextCallback callback);

    /**
     * @brief Process events belonging to the clipboard owner or current requestor.
     * @param event Borrowed Xlib event.
     * @return True when consumed by the clipboard.
     */
    bool Dispatch(const XEvent& event);

    /**
     * @brief Restrict an X11 wait to the remaining clipboard deadline.
     * @param wait Current event-pump idle budget.
     * @return Native wait budget in milliseconds.
     */
    [[nodiscard]] std::chrono::milliseconds GetWait(std::chrono::milliseconds wait) const;

    /**
     * @brief Refuse a transfer after its owner has stopped making progress.
     */
    void Expire();

private:

    /**
     * @brief Allocate a hidden X11 selection window.
     * @return Native window identity or XCB_WINDOW_NONE.
     */
    [[nodiscard]] xcb_window_t CreateSelectionWindow() const;

    /**
     * @brief Request the next supported clipboard text representation.
     */
    void Convert();

    /**
     * @brief Reply to an application asking for the stored clipboard selection.
     * @param request Incoming ICCCM selection request.
     */
    void Reply(const XSelectionRequestEvent& request);

    /**
     * @brief Receive a selection property's contents, including INCR transfers.
     * @param first True for the selection notification, false for an INCR data chunk.
     */
    void Receive(bool first);

    /**
     * @brief Finish the current transfer and reset state before calling application code.
     * @param text Decoded clipboard value or no value for failure.
     */
    void Finish(std::optional<std::u16string> text);

    /**
     * @brief Destroy the current requestor and discard partial protocol data.
     */
    void ResetRead() noexcept;

    /**
     * @brief Connection which owns all XIDs and dispatches events.
     */
    X11Connection& backend_;

    /**
     * @brief Independent clipboard owner which survives individual UI window closure.
     */
    xcb_window_t owner_ = XCB_WINDOW_NONE;

    /**
     * @brief Unique requestor XID for the active asynchronous read.
     */
    xcb_window_t requestor_ = XCB_WINDOW_NONE;

    /**
     * @brief Standard ICCCM clipboard selection atom.
     */
    xcb_atom_t clipboard_ = XCB_ATOM_NONE;

    /**
     * @brief Atom used to advertise supported conversion targets.
     */
    xcb_atom_t targets_ = XCB_ATOM_NONE;

    /**
     * @brief Atom used by owners to announce ICCCM incremental transfers.
     */
    xcb_atom_t increment_ = XCB_ATOM_NONE;

    /**
     * @brief Private property name used on each fresh requestor.
     */
    xcb_atom_t property_ = XCB_ATOM_NONE;

    /**
     * @brief Accepted text formats in decreasing preference order.
     */
    std::array<xcb_atom_t, 4> formats_{};

    /**
     * @brief Current selection contents in UTF-8, empty if ownership was lost.
     */
    std::string text_;

    /**
     * @brief Callback waiting for the active conversion.
     */
    ClipboardTextCallback callback_;

    /**
     * @brief Most recent deadline for receiving a selection event or an INCR chunk.
     */
    std::chrono::steady_clock::time_point deadline_;

    /**
     * @brief Index of the representation currently requested.
     */
    std::size_t format_ = 0;

    /**
     * @brief True while an incoming property is being supplied in chunks.
     */
    bool incremental_ = false;

    /**
     * @brief Accumulated selection bytes for the current incremental reply.
     */
    std::string incoming_;
};

}

#endif

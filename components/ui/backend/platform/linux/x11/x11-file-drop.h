/**
 * @file x11-file-drop.h
 * @brief Receives the Xdnd file drag protocol for a desktop client window.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_X11_FILE_DROP_H
#define NXR_UI_BACKEND_PLATFORM_X11_FILE_DROP_H

#include "include/core/SkPoint.h"

#include <X11/Xlib.h>
#include <xcb/xcb.h>

#include <array>
#include <optional>
#include <string>

namespace XOS::UI {
class Window;
}

namespace XOS::UI::Detail {

/**
 * @brief Negotiates a copy-only file drop and reads X selection data without blocking for a source.
 */
class X11FileDrop final {
public:

    /**
     * @brief Announce Xdnd support and prepare the protocol atoms.
     * @param connection Borrowed XCB connection.
     * @param target Receiving client XID.
     * @param root Root XID used to convert drag coordinates.
     */
    X11FileDrop(xcb_connection_t* connection, xcb_window_t target, xcb_window_t root);

    /**
     * @brief Accept Xdnd messages, selection notifications and incremental property updates.
     * @param window Backend receiving the final local paths.
     * @param event Borrowed event from the normal X11 queue.
     * @return True if the event belonged to the file-drop protocol.
     */
    bool Dispatch(Window& window, const XEvent& event);

private:

    /**
     * @brief Index of each atom interned in one X11 request batch.
     */
    enum AtomIndex {
        /**
         * @brief X11 atom for aware negotiation.
         */
        AWARE,

        /**
         * @brief X11 atom for enter negotiation.
         */
        ENTER,

        /**
         * @brief X11 atom for position negotiation.
         */
        POSITION,

        /**
         * @brief X11 atom for status negotiation.
         */
        STATUS,

        /**
         * @brief X11 atom for leave negotiation.
         */
        LEAVE,

        /**
         * @brief X11 atom for drop negotiation.
         */
        DROP,

        /**
         * @brief X11 atom for finished negotiation.
         */
        FINISHED,

        /**
         * @brief X11 atom for type list negotiation.
         */
        TYPE_LIST,

        /**
         * @brief X11 atom for action copy negotiation.
         */
        ACTION_COPY,

        /**
         * @brief The selected identities changed.
         */
        SELECTION,

        /**
         * @brief X11 atom for uri list negotiation.
         */
        URI_LIST,

        /**
         * @brief X11 atom for property negotiation.
         */
        PROPERTY,

        /**
         * @brief X11 atom for incremental negotiation.
         */
        INCREMENTAL,

        /**
         * @brief X11 atom for count negotiation.
         */
        COUNT
    };

    /**
     * @brief Track one source separately from the previous asynchronous selection read.
     */
    struct Drag {
        /**
         * @brief Native Xdnd source, or zero when idle.
         */
        xcb_window_t source_ = XCB_WINDOW_NONE;

        /**
         * @brief Negotiated protocol version.
         */
        unsigned version_ = 0;

        /**
         * @brief True if the drag offers text/uri-list.
         */
        bool files_ = false;

        /**
         * @brief Latest logical client location.
         */
        SkPoint point_ = SkPoint::Make(-1, -1);

        /**
         * @brief Current acceptance of a copy action at the drag location.
         */
        bool accepts_ = false;

        /**
         * @brief Native selection timestamp to match the conversion reply.
         */
        xcb_timestamp_t timestamp_ = XCB_CURRENT_TIME;

        /**
         * @brief True when a selection conversion was sent.
         */
        bool receiving_ = false;

        /**
         * @brief True while the source publishes INCR property chunks.
         */
        bool incremental_ = false;

        /**
         * @brief Accumulated MIME bytes for an incremental selection.
         */
        std::string bytes_;
    };

    /**
     * @brief Convert root pixels to client logical coordinates and update acceptance.
     * @param window Backend used for scale and drop-zone hit testing.
     * @param message Native XdndPosition message.
     */
    void Move(Window& window, const XClientMessageEvent& message);

    /**
     * @brief Read the next available file list property.
     * @param window Backend receiving a complete list.
     */
    void ReadSelection(Window& window);

    /**
     * @brief Complete the native source handshake and clear the active receive state.
     * @param accepted True when application delivery accepted the file copy.
     */
    void Finish(bool accepted) noexcept;

    /**
     * @brief Acknowledge the captured source even if a drop callback started another drag.
     * @param drag Completed native transfer.
     * @param accepted True when application delivery accepted the paths.
     */
    void ReplyFinished(const Drag& drag, bool accepted) noexcept;

    /**
     * @brief Send a synthetic Xdnd reply directly to the input source.
     * @param message Wire message atom.
     * @param destination Source HWND-equivalent XID.
     * @param flags Copy acceptance and status flags.
     * @param action Negotiated action atom, or zero.
     */
    void
    Reply(xcb_atom_t message, xcb_window_t destination, unsigned flags, xcb_atom_t action) noexcept;

    /**
     * @brief Borrowed live display connection.
     */
    xcb_connection_t* connection_;

    /**
     * @brief Client window that receives file drops.
     */
    xcb_window_t target_;

    /**
     * @brief Root window associated with incoming positions.
     */
    xcb_window_t root_;

    /**
     * @brief Cached Xdnd atoms reused on drag motion.
     */
    std::array<xcb_atom_t, COUNT> atoms_{};

    /**
     * @brief Latest drag or selection transfer.
     */
    Drag drag_;

    /**
     * @brief Cached client origin in physical root coordinates for cheap drag motion.
     */
    std::optional<SkIPoint> origin_;
};

}

#endif

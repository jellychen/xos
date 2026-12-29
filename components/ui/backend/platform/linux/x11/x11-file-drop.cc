/**
 * @file x11-file-drop.cc
 * @brief Accepts copy-only file drops through Xdnd selection messages.
 */

#include "x11-file-drop.h"

#include "../file-uri-list.h"
#include "../../../window.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Maximum advertised or incremental file URI payload in bytes.
 */
constexpr std::size_t kFileListLimit = 4 * 1024 * 1024;

}

/**
 * @brief Batch protocol atom lookups and advertise Xdnd version 5.
 * @param connection Live XCB connection.
 * @param target Receiving client window.
 * @param root Associated X11 root window.
 */
X11FileDrop::X11FileDrop(xcb_connection_t* connection, xcb_window_t target, xcb_window_t root)
    : connection_(connection), target_(target), root_(root) {
    constexpr std::array<const char*, COUNT> kNames{
        "XdndAware",
        "XdndEnter",
        "XdndPosition",
        "XdndStatus",
        "XdndLeave",
        "XdndDrop",
        "XdndFinished",
        "XdndTypeList",
        "XdndActionCopy",
        "XdndSelection",
        "text/uri-list",
        "_NXR_FILE_DROP",
        "INCR"};
    std::array<xcb_intern_atom_cookie_t, COUNT> requests;
    for (std::size_t index = 0; index < requests.size(); ++index) {
        requests[index] =
            xcb_intern_atom(connection_, false, std::strlen(kNames[index]), kNames[index]);
    }
    for (std::size_t index = 0; index < requests.size(); ++index) {
        const std::unique_ptr<xcb_intern_atom_reply_t, decltype(&std::free)> reply(
            xcb_intern_atom_reply(connection_, requests[index], nullptr), std::free);
        if (reply) {
            atoms_[index] = reply->atom;
        }
    }
    constexpr std::uint32_t kVersion = 5;
    if (std::ranges::all_of(atoms_, [](auto atom) { return atom != XCB_ATOM_NONE; })) {
        xcb_change_property(
            connection_,
            XCB_PROP_MODE_REPLACE,
            target_,
            atoms_[AWARE],
            XCB_ATOM_ATOM,
            32,
            1,
            &kVersion);
    }
}

/**
 * @brief Route client messages and selection property changes for this XID.
 * @param window Backend that provides application hit testing and file dispatch.
 * @param event Borrowed native event.
 * @return True when the event belonged to Xdnd.
 */
bool X11FileDrop::Dispatch(Window& window, const XEvent& event) {
    if (event.type == ConfigureNotify || event.type == ReparentNotify || event.type == MapNotify) {
        origin_.reset();
    }
    if (event.type == SelectionNotify && drag_.receiving_ &&
        event.xselection.selection == atoms_[SELECTION] &&
        event.xselection.target == atoms_[URI_LIST] &&
        (drag_.timestamp_ == XCB_CURRENT_TIME || event.xselection.time == drag_.timestamp_)) {
        if (event.xselection.property == atoms_[PROPERTY]) {
            ReadSelection(window);
        } else {
            Finish(false);
        }
        return true;
    }
    if (event.type == PropertyNotify && event.xproperty.atom == atoms_[PROPERTY] &&
        event.xproperty.state == PropertyNewValue && drag_.incremental_) {
        ReadSelection(window);
        return true;
    }
    if (event.type != ClientMessage || event.xclient.format != 32) {
        return false;
    }
    const auto& message = event.xclient;
    const auto  type    = message.message_type;
    const auto  source  = static_cast<xcb_window_t>(message.data.l[0]);
    if (type == atoms_[ENTER]) {
        if (drag_.receiving_) {
            Finish(false);
        }
        drag_              = {};
        const auto version = static_cast<std::uint32_t>(message.data.l[1]) >> 24;
        if (source == XCB_WINDOW_NONE || version < 3) {
            return true;
        }
        drag_.source_  = source;
        drag_.version_ = std::min(version, 5u);
        if ((message.data.l[1] & 1) == 0) {
            for (int index = 2; index < 5; ++index) {
                drag_.files_ |= static_cast<xcb_atom_t>(message.data.l[index]) == atoms_[URI_LIST];
            }
        } else {
            const auto request = xcb_get_property(
                connection_, false, source, atoms_[TYPE_LIST], XCB_ATOM_ATOM, 0, 1024);
            const std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> reply(
                xcb_get_property_reply(connection_, request, nullptr), std::free);
            if (reply && reply->format == 32 && reply->type == XCB_ATOM_ATOM) {
                const auto* types =
                    static_cast<const xcb_atom_t*>(xcb_get_property_value(reply.get()));
                drag_.files_ = std::find(types, types + reply->value_len, atoms_[URI_LIST]) !=
                               types + reply->value_len;
            }
        }
        return true;
    }
    if (!source || source != drag_.source_) {
        return false;
    }
    if (type == atoms_[POSITION] && !drag_.receiving_) {
        Move(window, message);
    } else if (type == atoms_[LEAVE] && !drag_.receiving_) {
        drag_ = {};
    } else if (type == atoms_[DROP] && !drag_.receiving_) {
        if (!drag_.accepts_ || !window.CanDropFiles(drag_.point_)) {
            Finish(false);
        } else {
            drag_.receiving_ = true;
            drag_.timestamp_ = static_cast<xcb_timestamp_t>(message.data.l[2]);
            xcb_delete_property(connection_, target_, atoms_[PROPERTY]);
            xcb_convert_selection(
                connection_,
                target_,
                atoms_[SELECTION],
                atoms_[URI_LIST],
                atoms_[PROPERTY],
                drag_.timestamp_);
            xcb_flush(connection_);
        }
    } else {
        return false;
    }
    return true;
}

/**
 * @brief Convert the native pointer location and publish copy-only acceptance.
 * @param window Shared runtime window whose scale is current.
 * @param message Borrowed position word and proposed action.
 */
void X11FileDrop::Move(Window& window, const XClientMessageEvent& message) {
    drag_.accepts_ = false;
    if (drag_.files_ && static_cast<xcb_atom_t>(message.data.l[4]) == atoms_[ACTION_COPY]) {
        if (!origin_) {
            const auto request = xcb_translate_coordinates(connection_, target_, root_, 0, 0);
            const std::unique_ptr<xcb_translate_coordinates_reply_t, decltype(&std::free)> reply(
                xcb_translate_coordinates_reply(connection_, request, nullptr), std::free);
            if (reply && reply->same_screen) {
                origin_ = SkIPoint::Make(reply->dst_x, reply->dst_y);
            }
        }
        const auto coordinates = static_cast<std::uint32_t>(message.data.l[2]);
        const auto scale       = window.GetMetrics().scale_;
        if (origin_ && scale > 0) {
            const int x    = static_cast<std::int16_t>(coordinates >> 16) - origin_->x();
            const int y    = static_cast<std::int16_t>(coordinates) - origin_->y();
            drag_.point_   = SkPoint::Make(x / scale, y / scale);
            drag_.accepts_ = window.CanDropFiles(drag_.point_);
        }
    }
    Reply(
        atoms_[STATUS],
        drag_.source_,
        drag_.accepts_ ? 3u : 2u,
        drag_.accepts_ ? atoms_[ACTION_COPY] : static_cast<xcb_atom_t>(XCB_ATOM_NONE));
}

/**
 * @brief Consume one file selection property and complete after the last payload chunk.
 * @param window Backend that receives complete decoded paths.
 */
void X11FileDrop::ReadSelection(Window& window) {
    const auto request = xcb_get_property(
        connection_,
        true,
        target_,
        atoms_[PROPERTY],
        XCB_GET_PROPERTY_TYPE_ANY,
        0,
        kFileListLimit / 4);
    const std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> reply(
        xcb_get_property_reply(connection_, request, nullptr), std::free);
    if (!reply || reply->bytes_after || !window.CanDropFiles(drag_.point_)) {
        Finish(false);
        return;
    }
    if (!drag_.incremental_ && reply->type == atoms_[INCREMENTAL]) {
        drag_.incremental_ = true;
        xcb_flush(connection_);
        return;
    }
    const auto size = static_cast<std::size_t>(xcb_get_property_value_length(reply.get()));
    if (reply->type != atoms_[URI_LIST] || reply->format != 8 ||
        size > kFileListLimit - drag_.bytes_.size()) {
        Finish(false);
        return;
    }
    try {
        if (size) {
            drag_.bytes_.append(
                static_cast<const char*>(xcb_get_property_value(reply.get())), size);
            if (drag_.incremental_) {
                xcb_flush(connection_);
                return;
            }
        }
        auto       files     = ParseFileUriList(drag_.bytes_);
        const auto completed = std::exchange(drag_, {});
        ReplyFinished(completed, window.DispatchFileDrop({completed.point_, std::move(files)}));
    } catch (...) {
        Finish(false);
    }
}

/**
 * @brief Acknowledge the native drop after receiving the whole local file list.
 * @param accepted True for a completed copy delivery.
 */
void X11FileDrop::Finish(bool accepted) noexcept {
    ReplyFinished(std::exchange(drag_, {}), accepted);
}

/**
 * @brief Send the completion to the original Xdnd source.
 * @param drag Captured protocol state of the completed transfer.
 * @param accepted Whether the file paths were delivered.
 */
void X11FileDrop::ReplyFinished(const Drag& drag, bool accepted) noexcept {
    const bool reportsAction = drag.version_ >= 5 && accepted;
    if (drag.source_) {
        Reply(
            atoms_[FINISHED],
            drag.source_,
            reportsAction ? 1u : 0u,
            reportsAction ? atoms_[ACTION_COPY] : static_cast<xcb_atom_t>(XCB_ATOM_NONE));
    }
}

/**
 * @brief Reply to the Xdnd source while leaving window management unchanged.
 * @param message Native reply atom.
 * @param destination XID of the native drag source.
 * @param flags Status or finish flags.
 * @param action Accepted action or zero.
 */
void X11FileDrop::Reply(
    xcb_atom_t   message,
    xcb_window_t destination,
    unsigned     flags,
    xcb_atom_t   action) noexcept {
    xcb_client_message_event_t reply{};
    reply.response_type                                  = XCB_CLIENT_MESSAGE;
    reply.format                                         = 32;
    reply.window                                         = destination;
    reply.type                                           = message;
    reply.data.data32[0]                                 = target_;
    reply.data.data32[1]                                 = flags;
    reply.data.data32[message == atoms_[STATUS] ? 4 : 2] = action;
    xcb_send_event(
        connection_,
        false,
        destination,
        XCB_EVENT_MASK_NO_EVENT,
        reinterpret_cast<const char*>(&reply));
    xcb_flush(connection_);
}

}

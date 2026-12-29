/**
 * @file x11-clipboard.cc
 * @brief Transfers plain text through native X11 selections without a blocking event loop.
 */

#include "x11-clipboard.h"

#include "x11-connection.h"
#include "../../../unicode.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Number of seconds allowed between selection events.
 */
constexpr auto kTransferTimeout = std::chrono::seconds(5);

/**
 * @brief Decode a native selection without treating legacy Latin-1 as UTF-8.
 * @param bytes Content read from the X11 property.
 * @param type Native encoding atom.
 * @return Portable text when the representation is valid.
 */
std::optional<std::u16string> Decode(std::string_view bytes, xcb_atom_t type) {
    if (type == XCB_ATOM_STRING) {
        std::u16string text;
        text.reserve(bytes.size());
        for (unsigned char unit : bytes) {
            text.push_back(unit);
        }
        return text;
    }
    auto text = ToUtf16(bytes);
    if (!bytes.empty() && text.empty()) {
        return {};
    }
    return text;
}

}

/**
 * @brief Resolve the shared selection atoms and allocate a hidden selection owner.
 * @param backend Borrowed X11 connection.
 */
X11Clipboard::X11Clipboard(X11Connection& backend)
    : backend_(backend),
      owner_(CreateSelectionWindow()),
      clipboard_(backend.GetAtom("CLIPBOARD")),
      targets_(backend.GetAtom("TARGETS")),
      increment_(backend.GetAtom("INCR")),
      property_(backend.GetAtom("_NXR_CLIPBOARD")),
      formats_{
          backend.GetAtom("UTF8_STRING"),
          backend.GetAtom("text/plain;charset=utf-8"),
          backend.GetAtom("text/plain"),
          XCB_ATOM_STRING} {
}

/**
 * @brief Cancel selection transfers before disconnecting their underlying X11 connection.
 */
X11Clipboard::~X11Clipboard() {
    ResetRead();
    if (owner_) {
        xcb_destroy_window(backend_.connection_, owner_);
        xcb_flush(backend_.connection_);
    }
}

/**
 * @brief Retain a bounded UTF-8 selection and claim the desktop clipboard.
 * @param text Borrowed valid UTF-16 text.
 * @return True when ownership was confirmed by the server.
 */
bool X11Clipboard::SetText(std::u16string_view text) {
    if (!owner_ || !clipboard_ || !formats_.front()) {
        return false;
    }
    auto*      connection = backend_.connection_;
    auto       encoded    = ToUtf8(text);
    const auto requestLimit =
        static_cast<std::size_t>(xcb_get_maximum_request_length(connection)) * 4;

    /*
     * Outgoing transfers use one property request. Avoid claiming selections the server cannot
     * carry.
     */
    if (encoded.empty() || encoded.size() > kClipboardByteLimit ||
        encoded.size() + 32 > requestLimit) {
        return false;
    }
    xcb_set_selection_owner(connection, owner_, clipboard_, XCB_CURRENT_TIME);
    const auto cookie = xcb_get_selection_owner(connection, clipboard_);
    const std::unique_ptr<xcb_get_selection_owner_reply_t, decltype(&std::free)> reply(
        xcb_get_selection_owner_reply(connection, cookie, nullptr), std::free);
    if (!reply || reply->owner != owner_) {
        return false;
    }
    text_ = std::move(encoded);
    return true;
}

/**
 * @brief Start an asynchronous conversion transaction independent of UI window identity.
 * @param callback Owned completion function.
 * @return True when accepted.
 */
bool X11Clipboard::RequestText(ClipboardTextCallback callback) {
    if (!owner_ || !clipboard_ || !property_ || !formats_.front()) {
        return false;
    }
    auto*      connection = backend_.connection_;
    const auto cookie     = xcb_get_selection_owner(connection, clipboard_);
    const std::unique_ptr<xcb_get_selection_owner_reply_t, decltype(&std::free)> reply(
        xcb_get_selection_owner_reply(connection, cookie, nullptr), std::free);
    if (!reply || !reply->owner) {
        callback(std::nullopt);
        return true;
    }
    if (reply->owner == owner_) {
        callback(Decode(text_, formats_.front()));
        return true;
    }
    const auto requestor = CreateSelectionWindow();
    if (!requestor) {
        return false;
    }

    /*
     * A fresh XID prevents delayed replies from a previous request from modifying the new transfer.
     */
    auto previous = std::move(callback_);
    ResetRead();
    requestor_ = requestor;
    callback_  = std::move(callback);
    Convert();
    if (previous) {
        previous(std::nullopt);
    }
    return true;
}

/**
 * @brief Route ICCCM selection and property events for this clipboard.
 * @param event Xlib event borrowed during dispatch.
 * @return True if the event was handled.
 */
bool X11Clipboard::Dispatch(const XEvent& event) {
    if (event.type == SelectionClear && event.xselectionclear.window == owner_ &&
        event.xselectionclear.selection == clipboard_) {
        const auto cookie = xcb_get_selection_owner(backend_.connection_, clipboard_);
        const std::unique_ptr<xcb_get_selection_owner_reply_t, decltype(&std::free)> reply(
            xcb_get_selection_owner_reply(backend_.connection_, cookie, nullptr), std::free);

        /*
         * A newer write may already have reclaimed the selection before this older clear arrived.
         */
        if (!reply || reply->owner != owner_) {
            text_.clear();
        }
        return true;
    }
    if (event.type == SelectionRequest && event.xselectionrequest.owner == owner_ &&
        event.xselectionrequest.selection == clipboard_) {
        Reply(event.xselectionrequest);
        return true;
    }
    if (event.type == SelectionNotify && event.xselection.requestor == requestor_ &&
        event.xselection.selection == clipboard_ && event.xselection.target == formats_[format_]) {
        if (event.xselection.property == property_) {
            Receive(true);
        } else if (!event.xselection.property && ++format_ < formats_.size()) {
            Convert();
        } else {
            Finish(std::nullopt);
        }
        return true;
    }
    if (event.type == PropertyNotify && event.xproperty.window == requestor_ &&
        event.xproperty.atom == property_) {
        if (incremental_ && event.xproperty.state == PropertyNewValue) {
            Receive(false);
        }
        return true;
    }
    return false;
}

/**
 * @brief Limit the native wait to the clipboard's current expiry.
 * @param wait Event-pump idle budget.
 * @return Nonnegative wait bounded by the next transfer deadline.
 */
std::chrono::milliseconds X11Clipboard::GetWait(std::chrono::milliseconds wait) const {
    if (!callback_) {
        return wait;
    }
    const auto remaining =
        std::chrono::ceil<std::chrono::milliseconds>(deadline_ - std::chrono::steady_clock::now());
    return std::clamp(remaining, std::chrono::milliseconds::zero(), wait);
}

/**
 * @brief End a conversion that has stopped delivering selection events.
 */
void X11Clipboard::Expire() {
    if (callback_ && std::chrono::steady_clock::now() >= deadline_) {
        Finish(std::nullopt);
    }
}

/**
 * @brief Create an input-only selection endpoint invisible to window managers.
 * @return X11 window identity or none on failure.
 */
xcb_window_t X11Clipboard::CreateSelectionWindow() const {
    auto*                   connection = backend_.connection_;
    const auto              window     = xcb_generate_id(connection);
    constexpr std::uint32_t kMask      = XCB_EVENT_MASK_PROPERTY_CHANGE;
    const auto              request    = xcb_create_window_checked(
        connection,
        XCB_COPY_FROM_PARENT,
        window,
        backend_.screen_->root,
        0,
        0,
        1,
        1,
        0,
        XCB_WINDOW_CLASS_INPUT_ONLY,
        XCB_COPY_FROM_PARENT,
        XCB_CW_EVENT_MASK,
        &kMask);
    if (auto* error = xcb_request_check(connection, request)) {
        std::free(error);
        return XCB_WINDOW_NONE;
    }
    return xcb_connection_has_error(connection) ? static_cast<xcb_window_t>(XCB_WINDOW_NONE)
                                                : window;
}

/**
 * @brief Ask the selection owner for the current preferred text type.
 */
void X11Clipboard::Convert() {
    auto* connection = backend_.connection_;
    deadline_        = std::chrono::steady_clock::now() + kTransferTimeout;
    xcb_convert_selection(
        connection, requestor_, clipboard_, formats_[format_], property_, XCB_CURRENT_TIME);
    xcb_flush(connection);
}

/**
 * @brief Supply clipboard target names or a bounded text property to the requestor.
 * @param request Native selection conversion request.
 */
void X11Clipboard::Reply(const XSelectionRequestEvent& request) {
    auto*                        connection = backend_.connection_;
    xcb_selection_notify_event_t reply{};
    reply.response_type        = XCB_SELECTION_NOTIFY;
    reply.time                 = request.time;
    reply.requestor            = request.requestor;
    reply.selection            = clipboard_;
    reply.target               = request.target;
    const auto        property = request.property ? request.property : request.target;
    xcb_void_cookie_t change{};
    if (request.target == targets_) {
        const std::array supported{targets_, formats_[0], formats_[1], formats_[2], formats_[3]};
        change = xcb_change_property_checked(
            connection,
            XCB_PROP_MODE_REPLACE,
            request.requestor,
            property,
            XCB_ATOM_ATOM,
            32,
            supported.size(),
            supported.data());
    } else if (std::find(formats_.begin(), formats_.end(), request.target) != formats_.end()) {
        std::string      latin;
        std::string_view bytes = text_;
        if (request.target == XCB_ATOM_STRING) {
            for (auto unit : ToUtf16(text_)) {
                latin.push_back(unit <= 0xff ? static_cast<char>(unit) : '?');
            }
            bytes = latin;
        }
        change = xcb_change_property_checked(
            connection,
            XCB_PROP_MODE_REPLACE,
            request.requestor,
            property,
            request.target,
            8,
            bytes.size(),
            bytes.data());
    }
    if (change.sequence) {
        if (auto* error = xcb_request_check(connection, change)) {
            std::free(error);
        } else {
            reply.property = property;
        }
    }

    /*
     * XSendEvent takes a complete 32-byte wire event, including its reserved tail.
     */
    std::array<char, 32> wire{};
    static_assert(sizeof(reply) <= sizeof(wire));
    std::memcpy(wire.data(), &reply, sizeof(reply));
    const auto notice = xcb_send_event_checked(
        connection, false, request.requestor, XCB_EVENT_MASK_NO_EVENT, wire.data());
    if (auto* error = xcb_request_check(connection, notice)) {
        std::free(error);
    }
    xcb_flush(connection);
}

/**
 * @brief Read a selection property with a bounded allocation, deleting it to acknowledge receipt.
 * @param first True when called from SelectionNotify.
 */
void X11Clipboard::Receive(bool first) {
    auto*      connection = backend_.connection_;
    const auto cookie     = xcb_get_property(
        connection,
        true,
        requestor_,
        property_,
        XCB_GET_PROPERTY_TYPE_ANY,
        0,
        kClipboardByteLimit / 4);
    const std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> reply(
        xcb_get_property_reply(connection, cookie, nullptr), std::free);
    if (!reply || reply->bytes_after) {
        Finish(std::nullopt);
        return;
    }

    const auto  length = static_cast<std::size_t>(xcb_get_property_value_length(reply.get()));
    const auto* data   = static_cast<const char*>(xcb_get_property_value(reply.get()));
    if (first && reply->type == increment_ && reply->format == 32 && length >= 4) {
        incremental_ = true;
        deadline_    = std::chrono::steady_clock::now() + kTransferTimeout;
        xcb_flush(connection);
        return;
    }
    if (reply->format != 8 || reply->type != formats_[format_] ||
        length > kClipboardByteLimit - incoming_.size()) {
        Finish(std::nullopt);
        return;
    }
    if (!incremental_) {
        Finish(Decode(std::string_view(data, length), reply->type));
    } else if (length) {
        incoming_.append(data, length);
        deadline_ = std::chrono::steady_clock::now() + kTransferTimeout;
        xcb_flush(connection);
    } else {
        Finish(Decode(incoming_, reply->type));
    }
}

/**
 * @brief Retire the native transfer before invoking its receiver.
 * @param text Decoded selection or no value.
 */
void X11Clipboard::Finish(std::optional<std::u16string> text) {
    auto callback = std::move(callback_);
    ResetRead();
    if (callback) {
        callback(std::move(text));
    }
}

/**
 * @brief Destroy the transaction window and reclaim partial incoming storage.
 */
void X11Clipboard::ResetRead() noexcept {
    if (requestor_) {
        xcb_destroy_window(backend_.connection_, std::exchange(requestor_, XCB_WINDOW_NONE));
    }
    format_      = 0;
    incremental_ = false;
    incoming_.clear();
    callback_ = {};
}

}

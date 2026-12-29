/**
 * @file x11-window.cc
 * @brief Implements X11 window input, raster submission and Present synchronization.
 */

#include "x11-window.h"

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
#include "../wpe-web-view.h"
#endif
#include "../../../key-event.h"

#include "x11-clipboard.h"

#include "x11-connection.h"
#include "x11-file-drop.h"
#include "x11-visual.h"
#include "../egl-renderer.h"
#include "../vulkan-surfaces.h"
#include "../../../pointer-event.h"
#include "../../../text-input-event.h"
#include "../../../text-input-state.h"
#include "../../../unicode.h"
#include "../../../window-options.h"

#include "include/core/SkPixmap.h"

#include <xcb/present.h>
#include <xcb/xcbext.h>
#include <X11/extensions/XInput2.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <xkbcommon/xkbcommon.h>
#include <X11/Xutil.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Explicit commands in the EWMH move and resize client message.
 */
enum MoveResizeDirection : std::uint32_t {
    /**
     * @brief Top left move resize direction for the x11 window.
     */
    TOP_LEFT = 0,

    /**
     * @brief Top move resize direction for the x11 window.
     */
    TOP,

    /**
     * @brief Top right move resize direction for the x11 window.
     */
    TOP_RIGHT,

    /**
     * @brief Right move resize direction for the x11 window.
     */
    RIGHT,

    /**
     * @brief Bottom right move resize direction for the x11 window.
     */
    BOTTOM_RIGHT,

    /**
     * @brief Bottom move resize direction for the x11 window.
     */
    BOTTOM,

    /**
     * @brief Bottom left move resize direction for the x11 window.
     */
    BOTTOM_LEFT,

    /**
     * @brief Left move resize direction for the x11 window.
     */
    LEFT,

    /**
     * @brief Move move resize direction for the x11 window.
     */
    MOVE,

    /**
     * @brief The user cancelled the request.
     */
    CANCEL = 11
};

/**
 * @brief Read a bounded atom list from the root or a client window.
 * @param connection Active XCB connection.
 * @param window Native window containing the list.
 * @param property Name of the atom-valued property.
 * @param predicate Check applied to the atoms in the reply.
 * @return True when a valid property was returned and the predicate matched.
 */
bool MatchAtomList(
    xcb_connection_t* connection,
    xcb_window_t      window,
    xcb_atom_t        property,
    auto              predicate) {
    const auto cookie =
        xcb_get_property(connection, false, window, property, XCB_ATOM_ATOM, 0, 1024);
    const std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> reply(
        xcb_get_property_reply(connection, cookie, nullptr), std::free);
    if (!reply || reply->format != 32 || reply->type != XCB_ATOM_ATOM) {
        return false;
    }
    const auto* atoms = static_cast<const xcb_atom_t*>(xcb_get_property_value(reply.get()));
    return predicate(atoms, atoms + reply->value_len);
}

}

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
/**
 * @brief Create a WPE browser in this window's client scene.
 * @param ready Callback on the UI thread once creation completes.
 * @return Owned browser, or null if the window closed or WPE is unavailable.
 */
std::shared_ptr<NativeWebView> X11Window::CreateNativeWebView(NativeWebView::ReadyCallback ready) {
    return IsClosed() ? nullptr
                      : CreateWpeWebView(
                            std::move(ready), egl_ ? egl_->GetActiveDisplay() : EGL_NO_DISPLAY);
}
#endif

/**
 * @brief Create a true-color native drawable, register it with Present and map it.
 * @param connection Borrowed X11 runtime.
 * @param options Initial size, title and resize behavior.
 */
X11Window::X11Window(X11Connection& connection, const WindowOptions& options)
    : Window(options),
      backend_(connection),
      resizable_(options.resizable_),
      min_size_(SkISize::Make(options.min_width_, options.min_height_)),
      max_size_(SkISize::Make(options.max_width_, options.max_height_)) {
    SetNativeKeyboardFocus(false);
    const bool useGpu = GetRequestedRenderMode() == RenderMode::GPU;
#if defined(NXR_UI_VULKAN)
    try_vulkan_ = useGpu;
#endif
    egl_candidates_ = useGpu ? 2 : 0;

    /*
     * A compositor material may need ARGB even for a normally decorated toplevel.
     */
    const bool explicitAlpha = IsPerPixelTransparent();
    const bool borderless    = options.borderless_ || explicitAlpha;
    resize_from_client_      = borderless && options.resizable_ && !options.popup_placement_;
    auto*       native       = backend_.connection_;
    const auto* screen       = backend_.screen_;
    xcb_atom_t  blur         = XCB_ATOM_NONE;
    if (options.backdrop_ != WindowBackdrop::NONE) {
        const auto atom = backend_.GetAtom("_KDE_NET_WM_BLUR_BEHIND_REGION");
        if (atom != XCB_ATOM_NONE) {
            /*
             * KWin advertises the property on the root. Interning an atom alone proves nothing.
             */
            const auto cookie = xcb_get_property(
                native, false, screen->root, atom, XCB_GET_PROPERTY_TYPE_ANY, 0, 0);
            const std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> reply(
                xcb_get_property_reply(native, cookie, nullptr), std::free);
            if ((reply && reply->type != XCB_ATOM_NONE) ||
                MatchAtomList(
                    native,
                    screen->root,
                    backend_.GetAtom("_NET_SUPPORTED"),
                    [atom](auto first, auto last) {
                        return std::find(first, last, atom) != last;
                    })) {
                blur = atom;
            }
        }
    }
    const auto argb        = (explicitAlpha || blur) ? FindArgbVisual(native, *screen) : 0;
    const bool transparent = explicitAlpha || (blur && argb);
    const auto visual      = transparent ? argb : screen->root_visual;
    if (!visual) {
        return;
    }
    native_visual_ = visual;
    depth_         = transparent ? 32 : screen->root_depth;
    if (transparent) {
        const auto colormap = xcb_generate_id(native);
        const auto create   = xcb_create_colormap_checked(
            native, XCB_COLORMAP_ALLOC_NONE, colormap, screen->root, visual);
        if (auto* error = xcb_request_check(native, create)) {
            std::free(error);
            return;
        }
        colormap_ = colormap;
    }
    metrics_.scale_ = backend_.GetScale();
    metrics_.pixel_width_ =
        std::clamp(static_cast<int>(std::lround(options.width_ * metrics_.scale_)), 1, 32767);
    metrics_.pixel_height_ =
        std::clamp(static_cast<int>(std::lround(options.height_ * metrics_.scale_)), 1, 32767);
    const auto          xid = xcb_generate_id(native);
    const std::uint32_t mask =
        XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_BUTTON_PRESS |
        XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION |
        XCB_EVENT_MASK_FOCUS_CHANGE | XCB_EVENT_MASK_ENTER_WINDOW | XCB_EVENT_MASK_LEAVE_WINDOW |
        XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE | XCB_EVENT_MASK_PROPERTY_CHANGE;
    const std::array<std::uint32_t, 5> values{
        0, 0, options.popup_placement_ ? 1u : 0u, mask, colormap_};
    auto  attributes      = static_cast<std::uint32_t>(XCB_CW_EVENT_MASK);
    auto* attributeValues = &values[3];
    if (transparent) {
        /*
         * Inherited root pixels and colormap are incompatible with a depth-32 child.
         */
        attributes |=
            XCB_CW_BACK_PIXEL | XCB_CW_BORDER_PIXEL | XCB_CW_OVERRIDE_REDIRECT | XCB_CW_COLORMAP;
        attributeValues = values.data();
    } else if (options.popup_placement_) {
        attributes |= XCB_CW_OVERRIDE_REDIRECT;
        attributeValues = &values[2];
    }
    const auto create = xcb_create_window_checked(
        native,
        depth_,
        xid,
        screen->root,
        0,
        0,
        metrics_.pixel_width_,
        metrics_.pixel_height_,
        0,
        XCB_WINDOW_CLASS_INPUT_OUTPUT,
        visual,
        attributes,
        attributeValues);
    if (auto* error = xcb_request_check(native, create)) {
        std::free(error);
        if (colormap_) {
            xcb_free_colormap(native, std::exchange(colormap_, XCB_NONE));
        }
        return;
    }
    if (xcb_connection_has_error(native)) {
        return;
    }

    xid_ = xid;
    if (blur && argb) {
        /*
         * An empty CARDINAL array covers the entire client, including subsequent resizes.
         */
        const auto set = xcb_change_property_checked(
            native, XCB_PROP_MODE_REPLACE, xid_, blur, XCB_ATOM_CARDINAL, 32, 0, nullptr);
        if (auto* error = xcb_request_check(native, set)) {
            std::free(error);
        } else {
            SetNativeBackdrop(options.backdrop_, WindowBackdropProvider::X11_KDE);
        }
    }

    /*
     * A zero initial user time asks the window manager to leave focus on
     * the window holding the pointer grab until the drag is committed.
     */
    if (options.show_without_activation_) {
        if (const auto time = backend_.GetAtom("_NET_WM_USER_TIME")) {
            constexpr std::uint32_t kNoActivation = 0;
            xcb_change_property(
                native,
                XCB_PROP_MODE_REPLACE,
                xid_,
                time,
                XCB_ATOM_CARDINAL,
                32,
                1,
                &kNoActivation);
        }
    }
    file_drop_                    = std::make_unique<X11FileDrop>(native, xid_, screen->root);
    xi_pointer_                   = backend_.SelectPointerInput(xid_);
    gc_                           = xcb_generate_id(native);
    const std::uint32_t exposures = 0;
    xcb_create_gc(native, gc_, xid_, XCB_GC_GRAPHICS_EXPOSURES, &exposures);
    protocols_     = backend_.GetAtom("WM_PROTOCOLS");
    delete_window_ = backend_.GetAtom("WM_DELETE_WINDOW");
    xcb_change_property(
        native, XCB_PROP_MODE_REPLACE, xid_, protocols_, XCB_ATOM_ATOM, 32, 1, &delete_window_);
    if (backend_.has_sync_ && options.resizable_ && !options.popup_placement_ &&
        options.render_mode_ != RenderMode::EXTERNAL) {
        sync_request_       = backend_.GetAtom("_NET_WM_SYNC_REQUEST");
        const auto property = backend_.GetAtom("_NET_WM_SYNC_REQUEST_COUNTER");
        if (sync_request_ && property) {
            sync_counter_ = xcb_generate_id(native);
            xcb_sync_create_counter(native, sync_counter_, {});
            xcb_change_property(
                native,
                XCB_PROP_MODE_REPLACE,
                xid_,
                property,
                XCB_ATOM_CARDINAL,
                32,
                1,
                &sync_counter_);
            xcb_change_property(
                native,
                XCB_PROP_MODE_APPEND,
                xid_,
                protocols_,
                XCB_ATOM_ATOM,
                32,
                1,
                &sync_request_);
        }
    }
    SetNativeTitle(options.title_);
    UpdateSizeHints();
    if (borderless || !options.draggable_ || !options.closable_ || !options.resizable_ ||
        !AllowsFrameAction(WindowFrameAction::MINIMIZE) ||
        !AllowsFrameAction(WindowFrameAction::MAXIMIZE)) {
        /*
         * When MWM_FUNC_ALL is present, additional flags indicate disabled WM functions.
         */
        constexpr std::uint32_t kFunctions   = 1u;
        constexpr std::uint32_t kDecorations = 2u;
        constexpr std::uint32_t kAll         = 1u << 0;
        constexpr std::uint32_t kResize      = 1u << 1;
        constexpr std::uint32_t kMove        = 1u << 2;
        constexpr std::uint32_t kMinimize    = 1u << 3;
        constexpr std::uint32_t kMaximize    = 1u << 4;
        constexpr std::uint32_t kClose       = 1u << 5;
        const auto              disabled     = (options.draggable_ ? 0u : kMove) |
                              (options.closable_ ? 0u : kClose) |
                              (AllowsFrameAction(WindowFrameAction::MINIMIZE) ? 0u : kMinimize) |
                              (options.resizable_ ? 0u : kResize) |
                              (AllowsFrameAction(WindowFrameAction::MAXIMIZE) ? 0u : kMaximize);
        const auto motif = backend_.GetAtom("_MOTIF_WM_HINTS");

        /*
         * Request only border, resize handles and title for a buttonless native frame.
         */
        constexpr std::uint32_t kBorder = 1u << 1, kResizeHandles = 1u << 2, kTitle = 1u << 3;
        const bool              specifyDecorations = borderless || !HasCaptionButtons();
        const std::array<std::uint32_t, 5> hints{
            (specifyDecorations ? kDecorations : 0u) | (disabled ? kFunctions : 0u),
            kAll | disabled,
            borderless ? 0u : kBorder | kTitle | (resizable_ ? kResizeHandles : 0u),
            0,
            0,
        };
        xcb_change_property(
            native, XCB_PROP_MODE_REPLACE, xid_, motif, motif, 32, hints.size(), hints.data());
    }

    /*
     * Preserve dialog modality and menu placement while asking the desktop
     * to omit every tool from its task list and workspace pager.
     */
    const bool tool = GetRole() == WindowRole::TOOL;
    if (tool) {
        const auto type = backend_.GetAtom(
            options.popup_placement_ ? "_NET_WM_WINDOW_TYPE_DROPDOWN_MENU"
            : options.modal_         ? "_NET_WM_WINDOW_TYPE_DIALOG"
                                     : "_NET_WM_WINDOW_TYPE_UTILITY");
        xcb_change_property(
            native,
            XCB_PROP_MODE_REPLACE,
            xid_,
            backend_.GetAtom("_NET_WM_WINDOW_TYPE"),
            XCB_ATOM_ATOM,
            32,
            1,
            &type);
    }
    if (tool || options.always_on_top_) {
        std::vector<xcb_atom_t> states;
        if (tool) {
            states.push_back(backend_.GetAtom("_NET_WM_STATE_SKIP_TASKBAR"));
            states.push_back(backend_.GetAtom("_NET_WM_STATE_SKIP_PAGER"));
        }
        if (options.modal_) {
            states.push_back(backend_.GetAtom("_NET_WM_STATE_MODAL"));
        }
        if (options.always_on_top_) {
            states.push_back(backend_.GetAtom("_NET_WM_STATE_ABOVE"));
        }
        xcb_change_property(
            native,
            XCB_PROP_MODE_REPLACE,
            xid_,
            backend_.GetAtom("_NET_WM_STATE"),
            XCB_ATOM_ATOM,
            32,
            states.size(),
            states.data());
    }
    if (auto owner = std::dynamic_pointer_cast<X11Window>(options.owner_)) {
        xcb_change_property(
            native,
            XCB_PROP_MODE_REPLACE,
            xid_,
            XCB_ATOM_WM_TRANSIENT_FOR,
            XCB_ATOM_WINDOW,
            32,
            1,
            &owner->xid_);
        if (options.popup_placement_ &&
            !PositionNativeToolPopup(*owner, *options.popup_placement_)) {
            DestroyNative();
            return;
        }
    }
    if (backend_.has_present_) {
        present_id_ = xcb_generate_id(native);
        present_events_ =
            xcb_register_for_special_xge(native, &xcb_present_id, present_id_, nullptr);
        if (present_events_) {
            const auto request = xcb_present_select_input_checked(
                native, present_id_, xid_, XCB_PRESENT_EVENT_MASK_COMPLETE_NOTIFY);
            if (auto* error = xcb_request_check(native, request)) {
                std::free(error);
                xcb_unregister_for_special_event(native, present_events_);
                present_events_ = nullptr;
            }
        }
    }
    if (IsFocusable() && backend_.input_method_ && backend_.input_style_) {
        if (backend_.input_style_ & XIMPreeditPosition) {
            XPoint spot{};
            auto   attributes = XVaCreateNestedList(0, XNSpotLocation, &spot, nullptr);
            input_context_    = XCreateIC(
                backend_.input_method_,
                XNInputStyle,
                backend_.input_style_,
                XNClientWindow,
                static_cast<::Window>(xid_),
                XNFocusWindow,
                static_cast<::Window>(xid_),
                XNPreeditAttributes,
                attributes,
                nullptr);
            XFree(attributes);
        } else {
            input_context_ = XCreateIC(
                backend_.input_method_,
                XNInputStyle,
                backend_.input_style_,
                XNClientWindow,
                static_cast<::Window>(xid_),
                XNFocusWindow,
                static_cast<::Window>(xid_),
                nullptr);
        }
        if (input_context_) {
            long filterMask = 0;
            if (!XGetICValues(input_context_, XNFilterEvents, &filterMask, nullptr)) {
                XSelectInput(backend_.display_, xid_, mask | filterMask);
            }
        }
    }
    if (!IsFocusable()) {
        XWMHints hints{};
        hints.flags = InputHint;
        hints.input = False;
        XSetWMHints(backend_.display_, xid_, &hints);
    }
    if (options.anchor_) {
        initial_anchor_ = options.anchor_;
        static_cast<void>(PlaceNative(*initial_anchor_));
    }
    xcb_map_window(native, xid_);
    xcb_flush(native);
}

/**
 * @brief Retire the XID if the common owner has not yet closed it.
 */
X11Window::~X11Window() {
    DestroyNative();
}

/**
 * @brief Translate a native X11 window event.
 * @param event Borrowed XCB event for this window.
 */
void X11Window::Dispatch(XEvent& event) {
    if (file_drop_ && file_drop_->Dispatch(*this, event)) {
        return;
    }
    switch (event.type) {
    case PropertyNotify:
        if (event.xproperty.atom == backend_.GetAtom("_NET_WM_STATE")) {
            /*
             * Read only on notification. A frame callback must not round-trip to X.
             */
            const auto horizontal = backend_.GetAtom("_NET_WM_STATE_MAXIMIZED_HORZ");
            const auto vertical   = backend_.GetAtom("_NET_WM_STATE_MAXIMIZED_VERT");
            const bool zoomed     = MatchAtomList(
                backend_.connection_, xid_, event.xproperty.atom, [&](auto first, auto last) {
                    return std::find(first, last, horizontal) != last &&
                           std::find(first, last, vertical) != last;
                });
            if (zoomed != maximized_) {
                maximized_ = zoomed;
                RequestFrame();
            }
        }
        break;
    case MapNotify:
        if (initial_anchor_) {
            static_cast<void>(PlaceNative(*initial_anchor_));
            initial_anchor_.reset();
        }
        mapped_          = true;
        verify_extent_   = true;
        refresh_pending_ = true;
        RequestFrame();
        break;
    case UnmapNotify:
        ReleaseTileCaches();
        mapped_          = false;
        refresh_pending_ = false;
        expose_pending_  = false;
        next_sync_.reset();
        configured_sync_.reset();
        ResetPresentClock();
        SetNativeKeyboardFocus(false);
        UpdateTextInput();
        DispatchPointer({PointerEvent::Type::CANCEL});
        break;
    case Expose:
        if (event.xexpose.count == 0) {
            /*
             * A locally queued event has no server request serial.
             */
            if (event.xexpose.send_event && event.xexpose.serial == 0) {
                redraw_pending_ = true;
            } else {
                expose_pending_ = true;
            }
        }
        break;
    case ConfigureNotify:
        NotifyDesktopPlacementChanged();
        if (client_origin_) {
            client_origin_.reset();
            RequestFrame();
        }
        if (next_sync_ || metrics_.pixel_width_ != event.xconfigure.width ||
            metrics_.pixel_height_ != event.xconfigure.height) {
            if (next_sync_) {
                configured_sync_ = std::exchange(next_sync_, std::nullopt);
            }
            verify_extent_         = true;
            metrics_.pixel_width_  = event.xconfigure.width;
            metrics_.pixel_height_ = event.xconfigure.height;

            /*
             * Paint once after the batch, even when shrinking generates no Expose.
             */
            redraw_pending_ = mapped_;
            RequestGeometryFrame();
        }
        refresh_pending_ = true;
        break;
    case FocusIn:
        SetNativeKeyboardFocus(true);
        UpdateTextInput();
        break;
    case FocusOut:
        SetNativeKeyboardFocus(false);
        UpdateTextInput();
        DispatchPointer({PointerEvent::Type::CANCEL});
        break;
    case KeyPress:
    case KeyRelease: HandleKey(event.xkey); break;
    case DestroyNotify:
        destroyed_ = true;
        Close();
        break;
    case ClientMessage:
        if (event.xclient.message_type == protocols_ && event.xclient.format == 32) {
            const auto protocol = static_cast<xcb_atom_t>(event.xclient.data.l[0]);
            if (protocol == delete_window_) {
                static_cast<void>(RequestClose());
            } else if (sync_counter_ && protocol == sync_request_) {
                next_sync_ = xcb_sync_int64_t{
                    static_cast<std::int32_t>(event.xclient.data.l[3]),
                    static_cast<std::uint32_t>(event.xclient.data.l[2])};
            }
        }
        break;
    case MotionNotify:
        if (!xi_pointer_ || event.xmotion.send_event) {
            ForwardPointer(
                {PointerEvent::Type::MOVE,
                 static_cast<float>(event.xmotion.x),
                 static_cast<float>(event.xmotion.y)});
        }
        break;
    case EnterNotify:
        if (!xi_pointer_ || event.xcrossing.send_event) {
            ForwardPointer(
                {PointerEvent::Type::MOVE,
                 static_cast<float>(event.xcrossing.x),
                 static_cast<float>(event.xcrossing.y)});
        }
        break;
    case LeaveNotify:
        if (!xi_pointer_ || event.xcrossing.send_event) {
            ForwardPointerLeave();
        }
        break;
    case ButtonPress:
    case ButtonRelease: {
        if (!xi_pointer_ || event.xbutton.send_event) {
            const auto& button = event.xbutton;
            ForwardButton(
                {.type_ =
                     event.type == ButtonPress ? PointerEvent::Type::DOWN : PointerEvent::Type::UP,
                 .x_                = static_cast<float>(button.x),
                 .y_                = static_cast<float>(button.y),
                 .extend_selection_ = (button.state & ShiftMask) != 0,
                 .toggle_selection_ = (button.state & ControlMask) != 0},
                button.button,
                button.x_root,
                button.y_root,
                button.time);
        }
        break;
    }
    }
}

/**
 * @brief Preserve fractional client coordinates while applying the window's DPI ratio.
 * @param event Portable event with physical coordinates and logical scroll distance.
 */
void X11Window::ForwardPointer(PointerEvent event) {
    event.x_ /= metrics_.scale_;
    event.y_ /= metrics_.scale_;
    event.control_ = event.toggle_selection_;
    if (event.button_ != PointerEvent::Button::PRIMARY) {
        if (DispatchAuxiliaryButton(event) || event.type_ == PointerEvent::Type::UP ||
            event.button_ == PointerEvent::Button::MIDDLE) {
            return;
        }
        event.type_ = PointerEvent::Type::CONTEXT_MENU;
    }
    DispatchPointer(event);
}

/**
 * @brief Convert button actions from either native input protocol.
 * @param event Press or release positioned in physical client pixels.
 * @param button Native button number.
 * @param rootX Horizontal root coordinate in physical pixels.
 * @param rootY Vertical root coordinate in physical pixels.
 * @param time Timestamp to release the primary pointer grab.
 * @param device Master device to release, or zero for a core grab.
 */
void X11Window::ForwardButton(
    PointerEvent    event,
    unsigned        button,
    int             rootX,
    int             rootY,
    xcb_timestamp_t time,
    int             device) {
    if (event.type_ == PointerEvent::Type::DOWN && IsInputBlocked()) {
        return;
    }
    if (button == 1) {
        if (event.type_ == PointerEvent::Type::DOWN) {
            move_resize_atom_ = XCB_ATOM_NONE;
            press_x_          = rootX;
            press_y_          = rootY;
            press_time_       = time;
            press_device_     = device;
            if (BeginEdgeResize(event)) {
                return;
            }
        } else if (move_resize_atom_ && device == press_device_) {
            /*
             * An early button release can reach the client before the WM takes the grab.
             */
            const auto operation = std::exchange(move_resize_atom_, XCB_ATOM_NONE);
            static_cast<void>(SendMoveResize(operation, MoveResizeDirection::CANCEL));
            return;
        }
        ForwardPointer(event);
    } else if (button == 2 || button == 3) {
        event.button_ =
            button == 2 ? PointerEvent::Button::MIDDLE : PointerEvent::Button::SECONDARY;
        ForwardPointer(event);
    } else if (event.type_ == PointerEvent::Type::DOWN && button >= 4 && button <= 7) {
        event.type_          = PointerEvent::Type::SCROLL;
        event.scroll_source_ = PointerEvent::ScrollSource::WHEEL;
        switch (button) {
        case 4: event.scroll_y_ = -wheel_step_; break;
        case 5: event.scroll_y_ = wheel_step_; break;
        case 6: event.scroll_x_ = -wheel_step_; break;
        case 7: event.scroll_x_ = wheel_step_; break;
        }
        ForwardPointer(event);
    }
}

/**
 * @brief Clear the hosted pointer position after a native crossing.
 */
void X11Window::ForwardPointerLeave() {
    DispatchPointerLeave();
}

/**
 * @brief Report availability of independent X11 client-managed dropdown windows.
 * @return True on X11.
 */
bool X11Window::SupportsNativeToolPopup() const noexcept {
    return true;
}

/**
 * @brief Translate a menu to its owner's monitor without involving the window manager.
 * @param owner Parent X11 window.
 * @param placement Owner-client anchor and desired extent.
 * @return True after placing the menu on the relevant output.
 */
bool X11Window::PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) {
    auto* parent = dynamic_cast<X11Window*>(&owner);
    if (!parent || !parent->xid_ || !xid_) {
        return false;
    }
    auto* const native = backend_.connection_;
    if (!parent->client_origin_) {
        const auto request =
            xcb_translate_coordinates(native, parent->xid_, backend_.screen_->root, 0, 0);
        const std::unique_ptr<xcb_translate_coordinates_reply_t, decltype(&std::free)> reply(
            xcb_translate_coordinates_reply(native, request, nullptr), std::free);
        if (!reply || !reply->same_screen) {
            return false;
        }
        parent->client_origin_ = SkIPoint::Make(reply->dst_x, reply->dst_y);
    }
    const auto  origin = *parent->client_origin_;
    const auto  scale  = parent->metrics_.scale_;
    const auto& anchor = placement.anchor_;
    const auto  screen = SkRect::MakeXYWH(
        origin.x() + anchor.left() * scale,
        origin.y() + anchor.top() * scale,
        anchor.width() * scale,
        anchor.height() * scale);
    auto work =
        SkRect::MakeWH(backend_.screen_->width_in_pixels, backend_.screen_->height_in_pixels);
    if (const auto* output = backend_.FindOutput(screen.centerX(), screen.centerY())) {
        work = SkRect::MakeXYWH(output->x_, output->y_, output->width_, output->height_);
    }
    const auto result = PlaceToolPopup(
        screen,
        SkSize::Make(
            std::min(placement.size_.width(), 16384.f) * scale,
            std::min(placement.size_.height(), 16384.f) * scale),
        work,
        placement.align_right_,
        placement.beside_);
    if (!result) {
        return false;
    }
    const auto frame = result->round();
    if (frame != popup_frame_) {
        popup_frame_ = frame;
        const std::array<std::uint32_t, 4> values{
            static_cast<std::uint32_t>(frame.left()),
            static_cast<std::uint32_t>(frame.top()),
            static_cast<std::uint32_t>(std::max(1, frame.width())),
            static_cast<std::uint32_t>(std::max(1, frame.height()))};
        xcb_configure_window(
            native,
            xid_,
            XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH |
                XCB_CONFIG_WINDOW_HEIGHT,
            values.data());
        xcb_flush(native);
    }
    return true;
}

/**
 * @brief Deliver a physical key or normalize its text through the native input method.
 * @param event X11 key event after native filtering.
 */
void X11Window::HandleKey(XKeyEvent& event) {
    KeySym       symbol    = NoSymbol;
    unsigned int modifiers = 0;
    XkbLookupKeySym(backend_.display_, event.keycode, event.state, &modifiers, &symbol);
    const KeyEvent key{
        .code_      = event.keycode,
        .symbol_    = static_cast<std::uint32_t>(symbol),
        .time_ms_   = static_cast<std::uint32_t>(event.time),
        .pressed_   = event.type == KeyPress,
        .shift_     = (event.state & ShiftMask) != 0,
        .control_   = (event.state & ControlMask) != 0,
        .alt_       = (event.state & Mod1Mask) != 0,
        .super_     = (event.state & Mod4Mask) != 0,
        .caps_lock_ = (event.state & LockMask) != 0,
    };
    if (!key.pressed_) {
        DispatchKeyInput(key);
        return;
    }
    std::optional<TextCommand> command;
    const bool                 word = editor_enabled_ && (event.state & ControlMask);
    if (event.state & ControlMask) {
        if (symbol == XK_c || symbol == XK_C || symbol == XK_Insert) {
            command = TextCommand::COPY;
        } else if (symbol == XK_x || symbol == XK_X) {
            command = TextCommand::CUT;
        } else if (symbol == XK_v || symbol == XK_V) {
            command = TextCommand::PASTE;
        } else if (symbol == XK_a || symbol == XK_A) {
            command = TextCommand::SELECT_ALL;
        } else if (symbol == XK_z || symbol == XK_Z) {
            command = event.state & ShiftMask ? TextCommand::REDO : TextCommand::UNDO;
        } else if (symbol == XK_y || symbol == XK_Y) {
            command = TextCommand::REDO;
        }
    }
    if (!command && (event.state & ShiftMask)) {
        if (symbol == XK_Insert) {
            command = TextCommand::PASTE;
        } else if (symbol == XK_Delete && !word) {
            command = TextCommand::CUT;
        }
    }
    if (!command) {
        switch (symbol) {
        case XK_Left:  command = word ? TextCommand::PREVIOUS_WORD_START : TextCommand::LEFT; break;
        case XK_Right: command = word ? TextCommand::NEXT_WORD_START : TextCommand::RIGHT; break;
        case XK_Up:    command = TextCommand::UP; break;
        case XK_Down:  command = TextCommand::DOWN; break;
        case XK_Home:  command = TextCommand::HOME; break;
        case XK_End:   command = TextCommand::END; break;
        case XK_BackSpace:
            command = word ? TextCommand::DELETE_WORD_BACKWARD : TextCommand::BACKSPACE;
            break;
        case XK_Delete:
            command = word ? TextCommand::DELETE_WORD_FORWARD : TextCommand::DELETE_FORWARD;
            break;
        case XK_Return:
        case XK_KP_Enter:     command = TextCommand::ENTER; break;
        case XK_Tab:
        case XK_ISO_Left_Tab: command = TextCommand::TAB; break;
        case XK_Escape:       command = TextCommand::ESCAPE; break;
        case XK_space:
            if (!editor_enabled_) {
                command = TextCommand::ACTIVATE;
            }
            break;
        }
    }
    std::string text;
    Status      lookup = XLookupNone;
    if (editor_enabled_ && input_context_ && !(event.state & ControlMask)) {
        text.resize(64);
        int size =
            Xutf8LookupString(input_context_, &event, text.data(), text.size(), &symbol, &lookup);
        if (lookup == XBufferOverflow && size > 0 && size < 1048576) {
            text.resize(size);
            size = Xutf8LookupString(
                input_context_, &event, text.data(), text.size(), &symbol, &lookup);
        }
        if (size > 0 && (lookup == XLookupBoth || lookup == XLookupChars)) {
            text.resize(size);
        } else {
            text.clear();
        }
    }

    /*
     * XIM can replace the key's normal text or deliver a commit with no physical key at all.
     */
    char plain[8]{};
    if (!text.empty()) {
        xkb_keysym_to_utf8(key.symbol_, plain, sizeof(plain));
    }
    const bool composition = !text.empty() && (lookup == XLookupChars || text != plain);
    if (!composition && key.code_ && DispatchKeyInput(key)) {
        return;
    }

    /*
     * A lookup containing committed text is authoritative even when Return triggered it.
     */
    if (!text.empty() && static_cast<unsigned char>(text.front()) >= 32 && text.front() != 127) {
        TextInputEvent input;
        input.type_ = TextInputEvent::Type::COMMIT;
        input.text_ = ToUtf16(text);
        DispatchTextInput(input);
        return;
    }
    if (command && DispatchTextInput(MakeTextCommand(*command, (event.state & ShiftMask) != 0))) {
        return;
    }
    if (!editor_enabled_ || input_context_ || (event.state & ControlMask)) {
        return;
    }

    /*
     * Use the Unicode key symbol when no XIM server is installed.
     */
    char32_t unicode = 0;
    if ((symbol >= 32 && symbol <= 126) || (symbol >= 160 && symbol <= 255)) {
        unicode = static_cast<char32_t>(symbol);
    } else if ((symbol & 0xff000000) == 0x01000000) {
        unicode = static_cast<char32_t>(symbol & 0xffffff);
    }
    if (unicode && unicode <= 0x10ffff && !(unicode >= 0xd800 && unicode <= 0xdfff)) {
        TextInputEvent input;
        input.type_ = TextInputEvent::Type::COMMIT;
        if (unicode <= 0xffff) {
            input.text_.push_back(static_cast<char16_t>(unicode));
        } else {
            unicode -= 0x10000;
            input.text_.push_back(static_cast<char16_t>(0xd800 + (unicode >> 10)));
            input.text_.push_back(static_cast<char16_t>(0xdc00 + (unicode & 0x3ff)));
        }
        DispatchTextInput(input);
    }
}

/**
 * @brief Request candidate geometry only for an attached positioned preedit context.
 * @return Appropriate focus and candidate query for the negotiated XIM style.
 */
TextInputQuery X11Window::GetTextInputUpdateQuery() const noexcept {
    return HasNativeKeyboardFocus() && input_context_ &&
                   (backend_.input_style_ & XIMPreeditPosition)
               ? TextInputQuery::VISIBLE_CARET
               : TextInputQuery::SUMMARY;
}

/**
 * @brief Update the input method focus and a positioned preedit anchor.
 * @param state Current client editor context.
 */
void X11Window::UpdateNativeTextInput(const TextInputState& state) {
    const bool enabled         = state.enabled_ && HasNativeKeyboardFocus();
    const bool previous        = std::exchange(editor_enabled_, enabled);
    const auto previousSession = std::exchange(editor_focus_session_, state.focus_session_);
    if (!input_context_) {
        return;
    }
    if (previous && (!enabled || previousSession != state.focus_session_)) {
        /*
         * Reset pending input before moving the caret or releasing the native context focus.
         */
        if (auto* preedit = Xutf8ResetIC(input_context_)) {
            XFree(preedit);
        }
    }
    if (previous != enabled) {
        if (enabled) {
            XSetICFocus(input_context_);
        } else {
            XUnsetICFocus(input_context_);
        }
    }
    if (enabled && state.height_ > 0 && (backend_.input_style_ & XIMPreeditPosition)) {
        XPoint spot{
            static_cast<short>(std::clamp(state.x_ * metrics_.scale_, -32768.f, 32767.f)),
            static_cast<short>(
                std::clamp((state.y_ + state.height_) * metrics_.scale_, -32768.f, 32767.f))};
        auto attributes = XVaCreateNestedList(0, XNSpotLocation, &spot, nullptr);
        XSetICValues(input_context_, XNPreeditAttributes, attributes, nullptr);
        XFree(attributes);
    }
}

/**
 * @brief Ask the X11 window manager to perform an EWMH interactive move.
 * @return True if the root window advertises and receives the request.
 */
bool X11Window::BeginNativeMove() {
    return BeginMoveResize(MoveResizeDirection::MOVE);
}

/**
 * @brief Resolve a DPI-aware resize grip and leave maximized axes to the window manager.
 * @param event Primary press in physical client coordinates.
 * @return True if the press was handed off for resizing.
 */
bool X11Window::BeginEdgeResize(PointerEvent event) {
    const auto width  = static_cast<float>(metrics_.pixel_width_);
    const auto height = static_cast<float>(metrics_.pixel_height_);
    if (!resize_from_client_ || !mapped_ || IsClosed() || IsInputBlocked() ||
        !(event.x_ >= 0 && event.x_ < width && event.y_ >= 0 && event.y_ < height)) {
        return false;
    }
    constexpr float kGripWidth = 6;
    const auto      horizontal = std::min(kGripWidth * metrics_.scale_, width / 2);
    const auto      vertical   = std::min(kGripWidth * metrics_.scale_, height / 2);
    const bool      left       = event.x_ < horizontal;
    const bool      right      = event.x_ >= width - horizontal;
    const bool      top        = event.y_ < vertical;
    const bool      bottom     = event.y_ >= height - vertical;
    if (!left && !right && !top && !bottom) {
        return false;
    }
    const auto maxHorizontal = backend_.GetAtom("_NET_WM_STATE_MAXIMIZED_HORZ");
    const auto maxVertical   = backend_.GetAtom("_NET_WM_STATE_MAXIMIZED_VERT");
    const auto fullscreen    = backend_.GetAtom("_NET_WM_STATE_FULLSCREEN");
    const auto state         = backend_.GetAtom("_NET_WM_STATE");
    const auto locked =
        MatchAtomList(backend_.connection_, xid_, state, [&](auto first, auto last) {
            return std::find(first, last, fullscreen) != last ||
                   ((left || right) && std::find(first, last, maxHorizontal) != last) ||
                   ((top || bottom) && std::find(first, last, maxVertical) != last);
        });
    if (locked) {
        return false;
    }
    const auto direction = top      ? (left    ? TOP_LEFT
                                       : right ? TOP_RIGHT
                                               : TOP)
                           : bottom ? (left    ? BOTTOM_LEFT
                                       : right ? BOTTOM_RIGHT
                                               : BOTTOM)
                           : left   ? LEFT
                                    : RIGHT;
    return BeginMoveResize(direction);
}

/**
 * @brief Transfer the core or XI2 grab to the window manager for the active press.
 * @param direction Native movement or resizing operation.
 * @return True after sending the EWMH request.
 */
bool X11Window::BeginMoveResize(std::uint32_t direction) {
    auto*      connection = backend_.connection_;
    const auto root       = backend_.screen_->root;
    const auto move       = backend_.GetAtom("_NET_WM_MOVERESIZE");
    if (move_resize_atom_ || !move ||
        !MatchAtomList(
            connection, root, backend_.GetAtom("_NET_SUPPORTED"), [&](auto first, auto last) {
                return std::find(first, last, move) != last;
            })) {
        return false;
    }
    if (press_device_) {
        XIUngrabDevice(backend_.display_, press_device_, press_time_);
        XFlush(backend_.display_);
    } else {
        xcb_ungrab_pointer(connection, press_time_);
    }
    if (!SendMoveResize(move, direction)) {
        return false;
    }
    move_resize_atom_ = move;
    return true;
}

/**
 * @brief Deliver a client-frame operation to the root window with the original press coordinates.
 * @param operation Move/resize message atom.
 * @param direction Move, resize or cancel direction.
 * @return True when the native message was flushed.
 */
bool X11Window::SendMoveResize(xcb_atom_t operation, std::uint32_t direction) {
    auto*                      connection = backend_.connection_;
    xcb_client_message_event_t request{};
    request.response_type  = XCB_CLIENT_MESSAGE;
    request.format         = 32;
    request.window         = xid_;
    request.type           = operation;
    request.data.data32[0] = static_cast<std::uint32_t>(press_x_);
    request.data.data32[1] = static_cast<std::uint32_t>(press_y_);
    request.data.data32[2] = direction;
    request.data.data32[3] = direction == MoveResizeDirection::CANCEL ? 0 : 1;
    request.data.data32[4] = 1;
    std::array<char, 32> wire{};
    static_assert(sizeof(request) == sizeof(wire));
    std::memcpy(wire.data(), &request, sizeof(request));
    xcb_send_event(
        connection,
        false,
        backend_.screen_->root,
        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
        wire.data());
    return xcb_flush(connection) > 0;
}

/**
 * @brief Publish the encoded X11 selection through the application-owned request endpoint.
 * @param text Borrowed UTF-16 clipboard text.
 * @return True when the server accepted ownership.
 */
bool X11Window::SetNativeClipboardText(std::u16string_view text) {
    return backend_.Clipboard().SetText(text);
}

/**
 * @brief Request plain text from the application-wide X11 clipboard.
 * @param callback Owned clipboard completion.
 * @return True when accepted.
 */
bool X11Window::RequestNativeClipboardText(ClipboardTextCallback callback) {
    return backend_.Clipboard().RequestText(std::move(callback));
}

/**
 * @brief Queue a local exposure so paints enter through the native event dispatcher.
 */
void X11Window::ScheduleNativePaint() {
    XEvent event{};
    event.xexpose.type       = Expose;
    event.xexpose.display    = backend_.display_;
    event.xexpose.window     = xid_;
    event.xexpose.send_event = True;
    event.xexpose.width      = metrics_.pixel_width_;
    event.xexpose.height     = metrics_.pixel_height_;
    XPutBackEvent(backend_.display_, &event);
}

/**
 * @brief Resolve the latest output and satisfy an exposure after consuming buffered geometry.
 */
void X11Window::DispatchPendingUpdates() noexcept {
    if (IsClosed()) {
        return;
    }
    if (mapped_ && refresh_pending_) {
        UpdateRefresh();
    }
    const bool exposed = std::exchange(expose_pending_, false) && mapped_;
    const bool redraw  = std::exchange(redraw_pending_, false);
    if (exposed || redraw) {
        PaintFromNativeCallback(exposed);
    }
}

/**
 * @brief Use a Present notification to release a paced frame or handle a refused request.
 * @return True when a queued protocol event or error was consumed.
 */
bool X11Window::DispatchPresent() noexcept {
    if (!present_events_) {
        return false;
    }
    auto* connection = backend_.connection_;
    auto* event      = xcb_poll_for_special_event(connection, present_events_);
    if (!event && present_request_.sequence) {
        /*
         * A checked request keeps protocol errors out of Xlib's ordinary event and error path.
         * Poll it without a round trip so the server can still pace successful requests.
         */
        void*                reply = nullptr;
        xcb_generic_error_t* error = nullptr;
        if (xcb_poll_for_reply(connection, present_request_.sequence, &reply, &error)) {
            present_request_ = {};
            std::free(reply);
            if (error) {
                std::free(error);
                present_clock_invalid_ = true;
                DiscardNativeVSync();
            }

            /*
             * Reading the acknowledgement can also queue its Present event. Re-enter this
             * dispatch before the application waits on the native file descriptor again.
             */
            return true;
        }
        event = xcb_poll_for_special_event(connection, present_events_);
    }
    if (!event) {
        return false;
    }
    const auto& completion = *reinterpret_cast<xcb_present_complete_notify_event_t*>(event);
    if (HasNativeVSync() && completion.event_type == XCB_PRESENT_COMPLETE_NOTIFY &&
        completion.kind == XCB_PRESENT_COMPLETE_KIND_NOTIFY_MSC &&
        completion.serial == present_serial_) {
        DiscardPresentRequest();
        const auto sequence   = static_cast<std::uint64_t>(completion.msc);
        const auto nativeTime = static_cast<std::uint64_t>(completion.ust);
        if (!nativeTime ||
            (present_ust_ && (sequence <= present_msc_ || nativeTime <= present_ust_))) {
            /*
             * A successful NotifyMSC request can still complete without a usable refresh.
             */
            present_clock_invalid_ = true;
            DiscardNativeVSync();
            std::free(event);
            return true;
        }

        /*
         * A skipped refresh still provides a usable period when divided by the counter delta.
         */
        present_period_ = {};
        if (present_ust_) {
            const auto interval = (nativeTime - present_ust_) / (sequence - present_msc_);
            if (interval <= std::chrono::microseconds(std::chrono::seconds(1)).count()) {
                present_period_ = std::chrono::microseconds(interval);
            }
        }
        present_msc_      = sequence;
        present_ust_      = nativeTime;
        present_received_ = Clock::now();
        SignalVSync(sequence, nativeTime);
    }
    std::free(event);
    return true;
}

/**
 * @brief Invalidate any completion still in flight from the previous clock source.
 */
void X11Window::ResetPresentClock() noexcept {
    DiscardPresentRequest();
    ++present_serial_;
    present_msc_           = 0;
    present_ust_           = 0;
    present_period_        = {};
    present_clock_invalid_ = false;
    ResetVSync();
}

/**
 * @brief Drop error tracking when the current Present request completes or is superseded.
 */
void X11Window::DiscardPresentRequest() noexcept {
    if (const auto request = std::exchange(present_request_, {}); request.sequence) {
        xcb_discard_reply(backend_.connection_, request.sequence);
    }
}

/**
 * @brief Update the drawable frequency after a move or an output change.
 * @param topologyChanged True for a RandR display reconfiguration.
 */
void X11Window::UpdateRefresh(bool topologyChanged) noexcept {
    refresh_pending_ = false;
    const auto* output =
        backend_.GetWindowOutput(xid_, metrics_.pixel_width_, metrics_.pixel_height_);
    const auto id      = output ? output->id_ : 0;
    const auto refresh = output ? output->refresh_hz_ : 0;
    if (topologyChanged || output_id_ != id || metrics_.refresh_hz_ != refresh) {
        ResetPresentClock();
        NotifyDesktopPlacementChanged();
        output_id_           = id;
        metrics_.refresh_hz_ = refresh;
    }
}

/**
 * @brief Reflow the client at the new scale while retaining the WM-owned physical rectangle.
 * @param scale Current physical pixels per logical pixel.
 */
void X11Window::UpdateScale(float scale) noexcept {
    if (IsClosed() || metrics_.scale_ == scale) {
        return;
    }
    metrics_.scale_ = scale;
    if (resizable_) {
        UpdateSizeHints();
    }
    RequestGeometryFrame();
}

/**
 * @brief Set WM_SIZE_HINTS from the same scale used by drawing and input.
 */
void X11Window::UpdateSizeHints() noexcept {
    /*
     * ICCCM WM_SIZE_HINTS stores min and max width and height at words 5 through 8.
     */
    std::array<std::uint32_t, 18> hints{};
    const auto                    toPixels = [&](int size) {
        return std::clamp(static_cast<int>(std::lround(size * metrics_.scale_)), 1, 32767);
    };
    if (!resizable_ || min_size_.width() || min_size_.height()) {
        hints[0] |= 1u << 4;
        hints[5] = resizable_ ? toPixels(min_size_.width()) : metrics_.pixel_width_;
        hints[6] = resizable_ ? toPixels(min_size_.height()) : metrics_.pixel_height_;
    }
    if (!resizable_ || max_size_.width() || max_size_.height()) {
        hints[0] |= 1u << 5;
        hints[7] = resizable_ ? (max_size_.width() ? toPixels(max_size_.width()) : 32767)
                              : metrics_.pixel_width_;
        hints[8] = resizable_ ? (max_size_.height() ? toPixels(max_size_.height()) : 32767)
                              : metrics_.pixel_height_;
    }
    if (hints[0]) {
        xcb_change_property(
            backend_.connection_,
            XCB_PROP_MODE_REPLACE,
            xid_,
            XCB_ATOM_WM_NORMAL_HINTS,
            XCB_ATOM_WM_SIZE_HINTS,
            32,
            hints.size(),
            hints.data());
    }
}

/**
 * @brief Set the modern UTF-8 and legacy X11 title properties.
 * @param title UTF-8 title bytes.
 */
void X11Window::SetNativeTitle(std::string_view title) {
    const auto length     = std::min<std::size_t>(title.size(), 4096);
    auto*      connection = backend_.connection_;
    xcb_change_property(
        connection,
        XCB_PROP_MODE_REPLACE,
        xid_,
        backend_.GetAtom("_NET_WM_NAME"),
        backend_.GetAtom("UTF8_STRING"),
        8,
        length,
        title.data());
    xcb_change_property(
        connection,
        XCB_PROP_MODE_REPLACE,
        xid_,
        XCB_ATOM_WM_NAME,
        XCB_ATOM_STRING,
        8,
        length,
        title.data());
    xcb_flush(connection);
}

/**
 * @brief Borrow the presentation handle and current output from the exclusive window.
 * @return Native descriptor valid while the window is open, or an empty descriptor.
 */
NativeDrawable X11Window::GetExternalDrawable() const noexcept {
    if (IsClosed() || !xid_ || GetRequestedRenderMode() != RenderMode::EXTERNAL) {
        return {};
    }
    int        x{}, y{};
    ::Window   child{};
    const bool located = XTranslateCoordinates(
        backend_.display_, xid_, backend_.screen_->root, 0, 0, &x, &y, &child);
    return {
        .kind_      = NativeDrawable::Kind::X11,
        .display_   = backend_.display_,
        .xid_       = xid_,
        .visual_id_ = native_visual_,
        .screen_id_ = output_id_,
        .position_  = located ? std::optional{std::pair{x, y}} : std::nullopt};
}

/**
 * @brief Request a borderless client extent in logical units.
 * @param width Requested width in points.
 * @param height Requested height in points.
 * @return True when the native resize request was accepted.
 */
bool X11Window::SetClientSize(int width, int height) {
    if (IsClosed() || !xid_ || width < 1 || height < 1 || width > 16384 || height > 16384) {
        return false;
    }
    XResizeWindow(
        backend_.display_,
        xid_,
        std::max(1L, std::lround(width * metrics_.scale_)),
        std::max(1L, std::lround(height * metrics_.scale_)));
    XFlush(backend_.display_);
    return true;
}

/**
 * @brief Apply a window anchor using the platform work area.
 * @param anchor Reference point or element for positioning.
 * @return True if the operation succeeds.
 */
bool X11Window::PlaceNative(WindowAnchor anchor) {
    if (!xid_) {
        return false;
    }
    auto*      display = backend_.display_;
    const auto root    = backend_.screen_->root;

    /*
     * EWMH values have 32-bit wire format even on LP64.
     */
    const auto property = [&](xcb_window_t   window,
                              const char*    name,
                              unsigned       offset,
                              unsigned       count,
                              std::uint32_t* result) {
        const auto request = xcb_get_property(
            backend_.connection_,
            0,
            window,
            backend_.GetAtom(name),
            XCB_ATOM_CARDINAL,
            offset,
            count);
        auto*      reply = xcb_get_property_reply(backend_.connection_, request, nullptr);
        const bool ok    = reply && reply->format == 32 && reply->value_len == count;
        if (ok) {
            std::copy_n(
                static_cast<const std::uint32_t*>(xcb_get_property_value(reply)), count, result);
        }
        std::free(reply);
        return ok;
    };
    XWindowAttributes attr{};
    int               x = 0, y = 0;
    ::Window          child{};
    if (!XGetWindowAttributes(display, xid_, &attr) ||
        !XTranslateCoordinates(display, xid_, root, 0, 0, &x, &y, &child)) {
        return false;
    }
    auto work =
        SkIRect::MakeWH(backend_.screen_->width_in_pixels, backend_.screen_->height_in_pixels);
    if (const auto* out = backend_.FindOutput(x + attr.width / 2, y + attr.height / 2)) {
        work = SkIRect::MakeXYWH(out->x_, out->y_, out->width_, out->height_);
    }
    std::uint32_t desktop{}, area[4]{}, edges[4]{};
    property(root, "_NET_CURRENT_DESKTOP", 0, 1, &desktop);
    if (desktop < 65536 && property(root, "_NET_WORKAREA", desktop * 4, 4, area)) {
        const auto usable =
            SkIRect::MakeXYWH(int(area[0]), int(area[1]), int(area[2]), int(area[3]));
        if (SkIRect::Intersects(work, usable)) {
            static_cast<void>(work.intersect(usable));
        }
    }
    property(xid_, "_NET_FRAME_EXTENTS", 0, 4, edges);
    for (auto edge : edges) {
        if (edge > 65535) {
            return false;
        }
    }
    const int  dx = edges[0] + edges[1], dy = edges[2] + edges[3];
    const auto box = Detail::AnchorFrame(anchor, work, attr.width + dx, attr.height + dy);
    if (box.width() <= dx || box.height() <= dy) {
        return false;
    }
    XMoveResizeWindow(display, xid_, box.left(), box.top(), box.width() - dx, box.height() - dy);
    XFlush(display);
    return true;
}

/**
 * @brief Position the top-left corner in this backend's desktop coordinate system.
 * @param x Left edge in desktop units.
 * @param y Top edge in desktop units.
 * @return True when the native shell accepts the requested origin.
 */
bool X11Window::SetDesktopPosition(int x, int y) {
    if (IsClosed() || !xid_) {
        return false;
    }
    XMoveWindow(backend_.display_, xid_, x, y);
    XFlush(backend_.display_);
    return true;
}

/**
 * @brief Read the current client area in desktop coordinates.
 * @return Client rectangle in desktop coordinates.
 */
std::optional<SkRect> X11Window::GetDesktopClientBounds() const {
    int      x = 0, y = 0;
    ::Window child{};
    if (IsClosed() || !mapped_ || !xid_ ||
        !XTranslateCoordinates(
            backend_.display_, xid_, DefaultRootWindow(backend_.display_), 0, 0, &x, &y, &child)) {
        return std::nullopt;
    }
    return SkRect::MakeXYWH(x, y, metrics_.pixel_width_, metrics_.pixel_height_);
}

/**
 * @brief Return drawable metrics only while the X11 window is mapped.
 * @return Current raster size and display scale.
 */
WindowMetrics X11Window::GetNativeMetrics() const noexcept {
    return mapped_ ? metrics_ : WindowMetrics{};
}

/**
 * @brief Request the next X11 Present counter tick for this drawable.
 * @return True on an X server with a registered Present extension.
 */
bool X11Window::ArmVSync() {
    if (!HasNativeVSync()) {
        return false;
    }

    /*
     * Continue an active redraw at the adjacent native MSC. A fresh or explicit callback
     * starts at a future refresh selected by the server.
     */
    const bool adjacent = !HasPendingDisplayCallbacks() && present_period_.count() > 0 &&
                          Clock::now() - present_received_ <= 2 * present_period_ &&
                          present_msc_ < std::numeric_limits<std::uint64_t>::max();
    DiscardPresentRequest();
    present_request_ = xcb_present_notify_msc_checked(
        backend_.connection_,
        xid_,
        ++present_serial_,
        adjacent ? present_msc_ + 1 : 0,
        adjacent ? 0 : 1,
        0);
    return present_request_.sequence != 0;
}

/**
 * @brief Query the native display clock for this drawable.
 * @return True while a native subscription is supported.
 */
bool X11Window::HasNativeVSync() const noexcept {
    return present_events_ && !present_clock_invalid_;
}

/**
 * @brief Select the frame surface established when the window was opened.
 * @param metrics Current drawable size.
 * @return Skia surface in the configured rendering mode.
 */
sk_sp<SkSurface> X11Window::AcquireFrameSurface(WindowMetrics metrics) {
    if (verify_extent_) {
        geometry_query_ = xcb_get_geometry(backend_.connection_, xid_);
        xcb_flush(backend_.connection_);
    }
#if defined(NXR_UI_VULKAN)
    if (std::exchange(try_vulkan_, false)) {
        vulkan_ = CreateX11Vulkan(backend_.connection_, xid_, IsPerPixelTransparent());
    }
    if (vulkan_) {
        if (auto surface = vulkan_->Acquire(metrics)) {
            return surface;
        }
        if (vulkan_->IsValid()) {
            RequestFrame();
            return {};
        }
        vulkan_.reset();
    }
#endif
    while (!egl_ && egl_candidates_) {
        const auto display = backend_.GetEglDisplay(--egl_candidates_ != 0);
        if (display.handle_ != EGL_NO_DISPLAY) {
            ::Window nativeWindow = xid_;
            auto     candidate    = std::make_unique<EglRenderer>(
                display, &nativeWindow, native_visual_, IsPerPixelTransparent(), true);
            if (candidate->IsValid()) {
                egl_ = std::move(candidate);
            }
        }
    }
    if (egl_) {
        if (auto surface = egl_->Acquire(metrics, IsVSyncEnabled() && HasNativeVSync())) {
            return surface;
        }
        egl_->Finish();
        if (!egl_->IsValid()) {
            egl_.reset();
            if (egl_candidates_) {
                RequestFrame();
                return {};
            }
        }
    }
    return Window::AcquireFrameSurface(metrics);
}

/**
 * @brief Present the EGL framebuffer without GPU-to-CPU staging when a native surface is active.
 * @param surface Completed frame from the current drawing scope.
 * @return True once submitted to EGL or to the XCB bitmap path.
 */
bool X11Window::PresentFrameSurface(SkSurface& surface) {
    if (const auto query = std::exchange(geometry_query_, std::nullopt)) {
        auto*      actual = xcb_get_geometry_reply(backend_.connection_, *query, nullptr);
        const bool matches =
            actual && actual->width == surface.width() && actual->height == surface.height();
        std::free(actual);
        if (!matches) {
            /*
             * A newer ConfigureNotify may already be in the Xlib queue. Keep the sync
             * counter pending so the WM cannot reveal this obsolete framebuffer.
             */
            RequestFrame();
            return false;
        }
    }
    const auto revision  = GetPlacementRevision();
    bool       submitted = false;
    if (!surface.recordingContext()) {
        submitted = Window::PresentFrameSurface(surface);
    }
#if defined(NXR_UI_VULKAN)
    else if (vulkan_) {
        submitted = vulkan_->Present(surface);
    }
#endif
    else {
        submitted = egl_ && egl_->Swap(surface);
    }
    if (!submitted) {
        RequestFrame();
    } else if (revision == GetPlacementRevision()) {
        verify_extent_ = false;
    }

    /*
     * A nested configure during swap belongs to a future buffer. Never release
     * the window manager for that newer size using the previous frame.
     */
    if (submitted && sync_counter_ && configured_sync_ && revision == GetPlacementRevision()) {
        xcb_sync_set_counter(backend_.connection_, sync_counter_, *configured_sync_);
        configured_sync_.reset();
        xcb_flush(backend_.connection_);
    }
    return submitted && revision == GetPlacementRevision();
}

/**
 * @brief Restore the previous graphics context after XCB pixel submission.
 */
void X11Window::FinishFrameSurface() noexcept {
    if (const auto query = std::exchange(geometry_query_, std::nullopt)) {
        xcb_discard_reply(backend_.connection_, query->sequence);
    }
#if defined(NXR_UI_VULKAN)
    if (vulkan_) {
        vulkan_->Finish();
    }
#endif
    if (egl_) {
        egl_->Finish();
    }
}

/**
 * @brief Upload BGRA pixels in stripes that fit the server request limit.
 * @param pixels Borrowed top-down raster.
 * @return True when the requests were flushed to the X11 connection.
 */
bool X11Window::Present(const SkPixmap& pixels) {
    if (pixels.width() != metrics_.pixel_width_ || pixels.height() != metrics_.pixel_height_ ||
        pixels.width() > INT16_MAX || pixels.height() > INT16_MAX) {
        return false;
    }
    auto*      connection = backend_.connection_;
    const auto rowBytes   = pixels.rowBytes();
    const auto maxBytes = static_cast<std::size_t>(xcb_get_maximum_request_length(connection)) * 4;
    const auto rows     = maxBytes > 32 ? (maxBytes - 32) / rowBytes : 0;
    if (!rows) {
        return false;
    }
    const bool striped = rows < static_cast<std::size_t>(pixels.height());
    if (striped && (!raster_pixmap_ || pixels.width() > raster_capacity_.width() ||
                    pixels.height() > raster_capacity_.height())) {
        /*
         * Grow in chunks to avoid a server allocation and round trip for every drag pixel.
         */
        const auto width  = (pixels.width() + 255) & ~255;
        const auto height = (pixels.height() + 255) & ~255;
        const auto next   = xcb_generate_id(connection);
        const auto create =
            xcb_create_pixmap_checked(connection, depth_, next, xid_, width, height);
        if (auto* error = xcb_request_check(connection, create)) {
            std::free(error);
            return false;
        }
        if (raster_pixmap_) {
            xcb_free_pixmap(connection, raster_pixmap_);
        }
        raster_pixmap_   = next;
        raster_capacity_ = SkISize::Make(width, height);
    }
    for (int top = 0; top < pixels.height();) {
        const auto  count = std::min<std::size_t>(rows, pixels.height() - top);
        const auto* data  = static_cast<const std::uint8_t*>(pixels.addr(0, top));
        xcb_put_image(
            connection,
            XCB_IMAGE_FORMAT_Z_PIXMAP,
            striped ? raster_pixmap_ : xid_,
            gc_,
            pixels.width(),
            count,
            0,
            top,
            0,
            depth_,
            count * rowBytes,
            data);
        top += static_cast<int>(count);
    }
    if (striped) {
        xcb_copy_area(
            connection, raster_pixmap_, xid_, gc_, 0, 0, 0, 0, pixels.width(), pixels.height());
    }
    return xcb_flush(connection) > 0;
}

/**
 * @brief Unsubscribe and release the X11 window before disconnect.
 */
void X11Window::DestroyNative() noexcept {
#if defined(NXR_UI_VULKAN)
    vulkan_.reset();
#endif
    egl_.reset();
    if (!xid_) {
        return;
    }
    if (input_context_) {
        XDestroyIC(std::exchange(input_context_, nullptr));
    }
    auto* connection = backend_.connection_;
    backend_.Unregister(xid_);
    if (cursor_handle_) {
        xcb_free_cursor(connection, std::exchange(cursor_handle_, XCB_CURSOR_NONE));
    }
    if (present_events_) {
        DiscardPresentRequest();
        xcb_unregister_for_special_event(connection, present_events_);
        present_events_ = nullptr;
    }
    if (sync_counter_) {
        xcb_sync_destroy_counter(connection, std::exchange(sync_counter_, XCB_NONE));
    }
    if (raster_pixmap_) {
        xcb_free_pixmap(connection, std::exchange(raster_pixmap_, XCB_NONE));
    }
    xcb_free_gc(connection, gc_);
    if (!destroyed_) {
        xcb_destroy_window(connection, xid_);
    }
    if (colormap_) {
        xcb_free_colormap(connection, std::exchange(colormap_, XCB_NONE));
    }
    xid_ = XCB_WINDOW_NONE;
    xcb_flush(connection);
}

/**
 * @brief Send X11 iconification or EWMH window-state requests to the window manager.
 * @param action Operation requested by the custom caption.
 * @return True when dispatched to the native window manager.
 */
bool X11Window::PerformNativeFrameAction(WindowFrameAction action) {
    if (!xid_) {
        return false;
    }
    switch (action) {
    case WindowFrameAction::MINIMIZE: {
        const auto result =
            XIconifyWindow(backend_.display_, xid_, DefaultScreen(backend_.display_));
        XFlush(backend_.display_);
        return result != 0;
    }
    case WindowFrameAction::RESTORE:
        if (!mapped_) {
            xcb_map_window(backend_.connection_, xid_);
            return xcb_flush(backend_.connection_) > 0;
        }
        [[fallthrough]];
    case WindowFrameAction::MAXIMIZE:
        return RequestState(
            action == WindowFrameAction::MAXIMIZE,
            backend_.GetAtom("_NET_WM_STATE_MAXIMIZED_HORZ"),
            backend_.GetAtom("_NET_WM_STATE_MAXIMIZED_VERT"));
    case WindowFrameAction::HIDE:
        xcb_unmap_window(backend_.connection_, xid_);
        return xcb_flush(backend_.connection_) > 0;
    case WindowFrameAction::ACTIVATE: {
        xcb_map_window(backend_.connection_, xid_);
        xcb_client_message_event_t request{};
        request.response_type  = XCB_CLIENT_MESSAGE;
        request.format         = 32;
        request.window         = xid_;
        request.type           = backend_.GetAtom("_NET_ACTIVE_WINDOW");
        request.data.data32[0] = 1;
        request.data.data32[1] = XCB_CURRENT_TIME;
        xcb_send_event(
            backend_.connection_,
            false,
            backend_.screen_->root,
            XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
            reinterpret_cast<const char*>(&request));
        return xcb_flush(backend_.connection_) > 0;
    }
    case WindowFrameAction::TOGGLE_MAXIMIZE: {
        const auto horizontal = backend_.GetAtom("_NET_WM_STATE_MAXIMIZED_HORZ");
        const auto vertical   = backend_.GetAtom("_NET_WM_STATE_MAXIMIZED_VERT");
        const auto maximized  = MatchAtomList(
            backend_.connection_,
            xid_,
            backend_.GetAtom("_NET_WM_STATE"),
            [&](auto first, auto last) {
                return std::find(first, last, horizontal) != last &&
                       std::find(first, last, vertical) != last;
            });
        return RequestState(!maximized, horizontal, vertical);
    }
    case WindowFrameAction::BRING_TO_TOP: {
        const std::uint32_t mode = XCB_STACK_MODE_ABOVE;
        xcb_configure_window(backend_.connection_, xid_, XCB_CONFIG_WINDOW_STACK_MODE, &mode);
        return xcb_flush(backend_.connection_) > 0;
    }
    case WindowFrameAction::CLOSE: return false;
    }
    return false;
}

/**
 * @brief Request the EWMH above state without changing window focus.
 * @param enabled True to add the state.
 * @return True when the display accepted the request.
 */
bool X11Window::SetNativeAlwaysOnTop(bool enabled) {
    return RequestState(enabled, backend_.GetAtom("_NET_WM_STATE_ABOVE"));
}

/**
 * @brief Send an EWMH state request for this toplevel to the root window.
 * @param enabled True to add the named states, false to remove them.
 * @param first First state atom.
 * @param second Optional second state atom.
 * @return True when the event was flushed to the display.
 */
bool X11Window::RequestState(bool enabled, xcb_atom_t first, xcb_atom_t second) {
    if (!xid_ || first == XCB_ATOM_NONE) {
        return false;
    }
    xcb_client_message_event_t request{};
    request.response_type  = XCB_CLIENT_MESSAGE;
    request.format         = 32;
    request.window         = xid_;
    request.type           = backend_.GetAtom("_NET_WM_STATE");
    request.data.data32[0] = enabled ? 1 : 0;
    request.data.data32[1] = first;
    request.data.data32[2] = second;
    request.data.data32[3] = 1;
    xcb_send_event(
        backend_.connection_,
        false,
        backend_.screen_->root,
        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
        reinterpret_cast<const char*>(&request));
    return xcb_flush(backend_.connection_) > 0;
}

}

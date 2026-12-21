/**
 * @file x11-input.cc
 * @brief Exercises native X11 input, window management and frame presentation.
 */

#include "ui/builder/layout-builder.h"
#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/container/list-view.h"
#include "ui/view/controller/basic/canvas.h"
#include "ui/view/controller/basic/label.h"
#include "ui/view/controller/basic/text-field.h"

#include "common/functional/scope-exit.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <X11/extensions/XTest.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/Xlib-xcb.h>
#include <xcb/present.h>
#include <xcb/sync.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <unistd.h>

namespace {

/**
 * @brief Send the next Present counter request to the null window to obtain an X server error.
 */
bool rejectNextPresentRequest = false;

}

/**
 * @brief Issue a checked Present counter request through the installed XCB library.
 * @param connection Live XCB connection.
 * @param window Native drawable.
 * @param serial Client-selected Present completion serial.
 * @param target Native media-stream counter to wait for.
 * @param divisor Native phase modulus.
 * @param remainder Native phase remainder.
 * @return Sequence cookie for asynchronous error handling.
 */
extern "C" xcb_void_cookie_t __real_xcb_present_notify_msc_checked(
    xcb_connection_t* connection,
    xcb_window_t      window,
    std::uint32_t     serial,
    std::uint64_t     target,
    std::uint64_t     divisor,
    std::uint64_t     remainder);

/**
 * @brief Request a real protocol error when the private X11 test selects the fault.
 * @param connection Live XCB connection.
 * @param window Native drawable for requests outside the fault.
 * @param serial Client-selected Present completion serial.
 * @param target Native media-stream counter to wait for.
 * @param divisor Native phase modulus.
 * @param remainder Native phase remainder.
 * @return Sequence cookie from the real XCB request.
 */
extern "C" xcb_void_cookie_t __wrap_xcb_present_notify_msc_checked(
    xcb_connection_t* connection,
    xcb_window_t      window,
    std::uint32_t     serial,
    std::uint64_t     target,
    std::uint64_t     divisor,
    std::uint64_t     remainder) {
    if (std::exchange(rejectNextPresentRequest, false)) {
        window = XCB_WINDOW_NONE;
    }
    return __real_xcb_present_notify_msc_checked(connection, window, serial, target, divisor, remainder);
}

namespace XOS::UI {
namespace {

/**
 * @brief Find the test window under either the X11 root or a window-manager frame.
 * @param display Test connection to the native server.
 * @param window Subtree root.
 * @param title Unique window name assigned by the test.
 * @return The matching client XID, or None.
 */
::Window FindWindowInTree(Display* display, ::Window window, std::string_view title) {
    char* rawName = nullptr;
    if (XFetchName(display, window, &rawName) && rawName) {
        const std::unique_ptr<char, decltype(&XFree)> name(rawName, XFree);
        if (name.get() == title) {
            return window;
        }
    }
    ::Window     root     = None;
    ::Window     parent   = None;
    ::Window*    children = nullptr;
    unsigned int count    = 0;
    if (!XQueryTree(display, window, &root, &parent, &children, &count)) {
        return None;
    }
    const std::unique_ptr<::Window, decltype(&XFree)> owned(children, XFree);
    for (unsigned int index = 0; index < count; ++index) {
        if (const auto found = FindWindowInTree(display, children[index], title); found != None) {
            return found;
        }
    }
    return None;
}

/**
 * @brief Search a stable X11 tree while a window manager may reparent its client frames.
 * @param display Dedicated test connection.
 * @param root Root of the test display.
 * @param title Unique window name assigned by the fixture.
 * @return The matching client XID, or None.
 */
::Window FindWindow(Display* display, ::Window root, std::string_view title) {
    XGrabServer(display);
    const XOS::Common::ScopeExit ungrab([display]() noexcept {
        XUngrabServer(display);
        XFlush(display);
    });
    return FindWindowInTree(display, root, title);
}

/**
 * @brief Drive the native application until its event queue reaches a checkpoint.
 * @param app Application under test.
 * @param ready Predicate observing the checkpoint on the UI thread.
 * @return True when the checkpoint was reached before timing out.
 */
template <typename Predicate>
bool PumpUntil(Application& app, Predicate ready) {
    using namespace std::chrono_literals;
    const auto limit = Window::Clock::now() + 2s;
    while (!ready() && Window::Clock::now() < limit && app.Pump(20ms)) {
    }
    return ready();
}

}

/**
 * @brief Deliver a physical keystroke to an already mapped WebView release fixture.
 * @param title Unique title of the fixture's native window.
 * @return True when XTest submitted both sides of the keystroke.
 */
bool TypeX11WebViewKey(std::string_view title) {
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!connection) {
        return false;
    }
    auto*      display = connection.get();
    const auto window  = FindWindow(display, DefaultRootWindow(display), title);
    const auto key     = XKeysymToKeycode(display, XK_a);
    if (window == None || !key) {
        return false;
    }
    XSetInputFocus(display, window, RevertToParent, CurrentTime);
    const bool pressed  = XTestFakeKeyEvent(display, key, True, CurrentTime);
    const bool released = XTestFakeKeyEvent(display, key, False, CurrentTime);
    XSync(display, False);
    return pressed && released;
}

/**
 * @brief Test keyboard commands and compose isolation on an X11 display with Multi_key.
 * @return True when native events reach only the intended text editor.
 */
bool CheckX11Input() {
    bool reached = false;
    auto app     = Application::Create(BackendKind::X11);
    if (!app) {
        return false;
    }
    const auto title  = "NXR input check " + std::to_string(getpid());
    auto       window = app->OpenWindow({.title_ = title, .vsync_ = false});
    if (!window) {
        return false;
    }
    auto root   = std::make_shared<ElementGroup>();
    auto first  = std::make_shared<TextField>();
    auto second = std::make_shared<TextField>();
    if (!root->AddChild(first) || !root->AddChild(second)) {
        return false;
    }
    const auto host = ElementHost::Attach(window, root);
    if (!host || !PumpUntil(*app, [&] { return !second->GetBounds().isEmpty(); })) {
        return false;
    }

    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!connection) {
        return false;
    }
    auto* display          = connection.get();
    const auto desktopRoot = DefaultRootWindow(display);
    const auto native      = FindWindow(display, desktopRoot, title);
    if (native == None || !first->RequestFocus()) {
        return false;
    }

    XSetInputFocus(display, native, RevertToParent, CurrentTime);
    XSync(display, False);
    const auto protocols = XInternAtom(display, "WM_PROTOCOLS", False);
    const auto close     = XInternAtom(display, "WM_DELETE_WINDOW", False);
    window->SetCloseHandler([&] {
        reached = true;
        return false;
    });

    // A vetoed close message marks the end of each group on the same server connection.
    const auto sendKeys = [&](std::initializer_list<KeySym> keys, unsigned int modifiers = 0) {
        for (const auto key : keys) {
            XEvent event{};
            event.xkey.type        = KeyPress;
            event.xkey.display     = display;
            event.xkey.window      = native;
            event.xkey.root        = desktopRoot;
            event.xkey.state       = modifiers;
            event.xkey.keycode     = XKeysymToKeycode(display, key);
            event.xkey.same_screen = True;
            if (!event.xkey.keycode || !XSendEvent(display, native, False, KeyPressMask, &event)) {
                return false;
            }
        }
        XEvent marker{};
        marker.xclient.type         = ClientMessage;
        marker.xclient.window       = native;
        marker.xclient.message_type = protocols;
        marker.xclient.format       = 32;
        marker.xclient.data.l[0]    = static_cast<long>(close);
        reached                    = false;
        if (!XSendEvent(display, native, False, NoEventMask, &marker)) {
            return false;
        }
        XSync(display, False);
        return PumpUntil(*app, [&] { return reached; });
    };

    if (!sendKeys({XK_a, XK_Tab, XK_b}) || first->GetText() != "a" || second->GetText() != "b" ||
        !sendKeys({XK_z}, ControlMask) || !second->GetText().empty()) {
        std::cerr << "X11 typing, Tab navigation or Ctrl+Z failed\n";
        return false;
    }
    if (!sendKeys({XK_Multi_key, XK_apostrophe, XK_e}) || second->GetText() != "\xc3\xa9" ||
        !sendKeys({XK_z}, ControlMask) || !second->GetText().empty()) {
        std::cerr << "X11 local Compose did not commit the complete sequence\n";
        return false;
    }
    if (!sendKeys({XK_Multi_key, XK_apostrophe}) || !second->GetText().empty() ||
        !first->RequestFocus() || !sendKeys({XK_e}) || first->GetText() != "ae" ||
        !second->GetText().empty()) {
        std::cerr << "X11 Compose crossed an editor focus boundary\n";
        return false;
    }
    if (!sendKeys({XK_Multi_key, XK_apostrophe}) || first->GetText() != "ae") {
        return false;
    }
    XSetInputFocus(display, desktopRoot, RevertToParent, CurrentTime);
    XSetInputFocus(display, native, RevertToParent, CurrentTime);
    if (!sendKeys({XK_e}) || first->GetText() != "aee") {
        std::cerr << "X11 Compose survived loss of native keyboard focus\n";
        return false;
    }
    if (!first->SetText("alpha beta")) {
        return false;
    }
    first->SetSelection(0, 0);
    if (!sendKeys({XK_Right}, ControlMask) || host->GetTextInputState().caret_ != 6 ||
        !sendKeys({XK_BackSpace}, ControlMask) || first->GetText() != "beta") {
        std::cerr << "X11 word movement or deletion failed\n";
        return false;
    }
    return true;
}

/**
 * @brief Verify the native wheel stream against a real list and an isolated X11 display.
 * @param mode Empty for button scrolling, or precise or touchpad for a virtual evdev device.
 * @return True when deltas arrived once and the selected gesture follows the native frame clock.
 */
bool CheckX11Scroll(std::string_view mode) {
    using namespace std::chrono_literals;
    using Source = PointerEvent::ScrollSource;
    auto app     = Application::Create(BackendKind::X11);
    if (!app) {
        return false;
    }
    const auto title  = "NXR X11 scroll " + std::to_string(getpid());
    const auto window = app->OpenWindow(
        {.title_       = title,
         .width_       = 400,
         .height_      = 320,
         .vsync_       = !mode.empty(),
         .render_mode_ = RenderMode::CPU});
    const auto list = std::make_shared<ListView>();
    const auto host = ElementHost::Attach(window, list);
    if (!host ||
        !list->SetItems(
            50000, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {})) {
        return false;
    }
    list->SetSmoothScrolling(false);
    list->ScrollTo(mode == "touchpad" ? 800 : 300);
    std::vector<PointerEvent> scrolling;
    int                       presses = 0;
    bool                      entered = false;
    list->SetPointerHandler([&](const PointerEvent& event) {
        if (event.type_ == PointerEvent::Type::SCROLL) {
            scrolling.push_back(event);
        } else if (event.type_ == PointerEvent::Type::DOWN) {
            ++presses;
        } else if (
            event.type_ == PointerEvent::Type::MOVE && std::abs(event.x_ - 60) < 1 &&
            std::abs(event.y_ - 80) < 1) {
            entered = true;
        }
        return false;
    });
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!connection || !PumpUntil(*app, [&] { return !list->GetBounds().isEmpty(); })) {
        return false;
    }
    auto*      display = connection.get();
    const auto root    = DefaultRootWindow(display);
    const auto target  = FindWindow(display, root, title);
    if (target == None) {
        return false;
    }
    const auto scale = window->GetMetrics().scale_;
    const auto x     = static_cast<int>(std::lround(60 * scale));
    const auto y     = static_cast<int>(std::lround(80 * scale));
    XWarpPointer(display, None, target, 0, 0, 0, 0, x, y);
    XSync(display, False);
    if (!PumpUntil(*app, [&] { return entered; })) {
        std::cerr << "X11 scroll fixture never received pointer entry\n";
        return false;
    }

    if (mode == "touchpad") {
        if (!window->HasVSync()) {
            return false;
        }
        list->SetSmoothScrolling(true);
        const auto released = [&] {
            return !scrolling.empty() && scrolling.back().scroll_source_ == Source::FINGER_END;
        };
        std::cout << "X11 touchpad fixture ready" << std::endl;
        if (!PumpUntil(*app, released)) {
            std::cerr << "X11 did not report the paused touchpad release\n";
            return false;
        }
        double held = 800;
        for (const auto& event : scrolling) {
            held += event.scroll_y_;
        }
        if (scrolling.size() < 4 || !scrolling.front().scroll_begin_ || held >= 800 ||
            std::abs(held - list->GetScrollOffset()) > 0.01 || list->IsScrollAnimating()) {
            std::cerr << "A paused touchpad gesture moved beyond its contact deltas\n";
            return false;
        }
        scrolling.clear();
        std::cout << "X11 touchpad fling fixture ready" << std::endl;
        if (!PumpUntil(*app, released) || !list->IsScrollAnimating() || scrolling.size() < 4 ||
            !scrolling.front().scroll_begin_ || list->GetScrollOffset() <= held) {
            std::cerr << "The opposite-direction touchpad gesture did not start inertia\n";
            return false;
        }
        const auto  releasedAt  = list->GetScrollOffset();
        std::size_t pacedFrames = 0;
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            if (frame.display_paced_ && list->GetScrollOffset() > releasedAt) {
                ++pacedFrames;
            }
        });
        const bool settled = PumpUntil(*app, [&] { return !list->IsScrollAnimating(); });
        window->SetFrameSubmissionCallback({});
        std::cout << "XI2 finger release advanced " << list->GetScrollOffset() - releasedAt
                  << " pixels across " << pacedFrames << " paced frames\n";
        return settled && pacedFrames > 1 && list->GetRealizedCount() < 32;
    }

    if (mode == "precise") {
        std::cout << "X11 scroll fixture ready" << std::endl;
        if (!PumpUntil(*app, [&] { return scrolling.size() >= 6; })) {
            std::cerr << "Expected six fractional samples, received " << scrolling.size() << '\n';
            for (const auto& sample : scrolling) {
                std::cerr << "Sample x " << sample.scroll_x_ << ", y " << sample.scroll_y_ << '\n';
            }
            return false;
        }
        for (int index = 0; index < 5; ++index) {
            app->Pump(20ms);
        }
        float dx = 0;
        float dy = 0;
        for (const auto& event : scrolling) {
            if (event.scroll_source_ != PointerEvent::ScrollSource::WHEEL_FRACTION ||
                std::abs(event.scroll_x_) >= 48 || std::abs(event.scroll_y_) >= 48) {
                std::cerr << "Unexpected compatibility wheel or coarse axis event\n";
                return false;
            }
            dx += event.scroll_x_;
            dy += event.scroll_y_;
        }
        std::cout << "XI2 fractional scroll: " << scrolling.size() << " events, x " << dx << ", y "
                  << dy << ", list offset " << list->GetScrollOffset() << '\n';
        if (scrolling.size() != 6 || std::abs(std::abs(dx) - 24) >= 0.05f ||
            std::abs(dy - 72) >= 0.05f || std::abs(list->GetScrollOffset() - (300 + dy)) >= 0.05) {
            return false;
        }

        if (!window->HasVSync()) {
            std::cerr << "X11 scroll fixture has no native Present clock\n";
            return false;
        }
        list->SetSmoothScrolling(true);
        const auto initial      = list->GetScrollOffset();
        const auto expected     = initial + 24;
        bool       intermediate = false;
        bool       settled      = false;
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            if (frame.display_paced_) {
                const auto offset = list->GetScrollOffset();
                intermediate |= offset > initial && offset < expected - 0.05;
                settled |= std::abs(offset - expected) < 0.05 && !list->IsScrollAnimating();
            }
        });
        std::cout << "X11 paced scroll fixture ready" << std::endl;
        const bool animated = PumpUntil(*app, [&] { return settled; }) && intermediate;
        window->SetFrameSubmissionCallback({});
        if (!animated || scrolling.size() != 7 || list->IsScrollAnimating()) {
            std::cerr << "X11 fractional wheel pacing: intermediate " << intermediate
                      << ", settled " << settled << ", events " << scrolling.size() << '\n';
            return false;
        }
        std::cout << "XI2 fractional wheel advanced on native Present ticks and settled at "
                  << list->GetScrollOffset() << '\n';
        return true;
    }

    for (const auto button : {1, 5, 7}) {
        if (!XTestFakeButtonEvent(display, button, True, CurrentTime) ||
            !XTestFakeButtonEvent(display, button, False, CurrentTime)) {
            return false;
        }
    }
    XEvent legacy{};
    legacy.xbutton.type        = ButtonPress;
    legacy.xbutton.display     = display;
    legacy.xbutton.window      = target;
    legacy.xbutton.root        = root;
    legacy.xbutton.x           = x;
    legacy.xbutton.y           = y;
    legacy.xbutton.button      = 4;
    legacy.xbutton.same_screen = True;
    if (!XSendEvent(display, target, False, ButtonPressMask, &legacy)) {
        return false;
    }
    XSync(display, False);
    if (!PumpUntil(*app, [&] { return scrolling.size() >= 3; })) {
        std::cerr << "Expected three discrete samples, received " << scrolling.size() << '\n';
        return false;
    }
    for (int index = 0; index < 5; ++index) {
        app->Pump(20ms);
    }
    std::cout << "X11 native buttons: " << presses << " primary presses, " << scrolling.size()
              << " wheel events, list offset " << list->GetScrollOffset() << '\n';
    return presses == 1 && scrolling.size() == 3 && scrolling[0].scroll_y_ == 48 &&
           scrolling[1].scroll_x_ == 48 && scrolling[2].scroll_y_ == -48 &&
           std::ranges::all_of(
               scrolling,
               [](const auto& event) {
                   return event.scroll_source_ == PointerEvent::ScrollSource::WHEEL;
               }) &&
           list->GetScrollOffset() == 300;
}

/**
 * @brief Observe window state and stacking through an EWMH window manager.
 * @return True when native window actions, restoration and ordering are observed.
 */
bool CheckX11WindowActions() {
    auto app = Application::Create(BackendKind::X11);
    if (!app) {
        return false;
    }
    constexpr int initialWidth = 320;
    auto window = app->OpenWindow({
        .title_         = "NXR X11 frame actions",
        .width_         = initialWidth,
        .height_        = 240,
        .always_on_top_ = true,
        .render_mode_   = RenderMode::CPU});
    auto tool = app->OpenWindow({.title_ = "NXR X11 stacking tool", .tool_window_ = true});
    auto scene = std::make_shared<CanvasView>();
    scene->SetDrawHandler([](SkCanvas& canvas, const SkRect& bounds) {
        SkPaint paint;
        paint.setColor(bounds.width() > initialWidth ? SK_ColorGREEN : SK_ColorRED);
        canvas.drawRect(bounds, paint);
    });
    auto host = ElementHost::Attach(window, scene);
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!host || !tool || !connection || !PumpUntil(*app, [&] {
            return window->GetMetrics().pixel_width_ > 0 && tool->GetMetrics().pixel_width_ > 0;
        })) {
        return false;
    }
    auto* display = connection.get();
    const auto root = DefaultRootWindow(display);
    const auto native = FindWindow(display, root, "NXR X11 frame actions");
    const auto panel  = FindWindow(display, root, "NXR X11 stacking tool");
    if (!native || !panel) {
        return false;
    }
    const auto state = XInternAtom(display, "_NET_WM_STATE", False);
    const auto above = XInternAtom(display, "_NET_WM_STATE_ABOVE", False);
    const auto zoom = XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
    const auto stacking = XInternAtom(display, "_NET_CLIENT_LIST_STACKING", False);
    const auto read = [&](::Window target, Atom name, Atom expected, auto check) {
        Atom type = None;
        int format = 0;
        unsigned long count = 0;
        unsigned long remaining = 0;
        unsigned char* data = nullptr;
        const auto status = XGetWindowProperty(
            display, target, name, 0, 1024, False, expected, &type, &format, &count, &remaining, &data);
        const std::unique_ptr<unsigned char, decltype(&XFree)> property(data, XFree);
        return status == Success &&
               check(type == expected && format == 32
                         ? std::span(reinterpret_cast<const unsigned long*>(data), count)
                         : std::span<const unsigned long>{});
    };
    const auto hasState = [&](::Window target, Atom flag) {
        return read(target, state, XA_ATOM, [&](auto values) {
            return std::ranges::find(values, flag) != values.end();
        });
    };
    const auto onTop = [&](::Window raised, ::Window lower) {
        return read(root, stacking, XA_WINDOW, [&](auto values) {
            const auto top    = std::ranges::find(values, raised);
            const auto bottom = std::ranges::find(values, lower);
            return top != values.end() && bottom < top;
        });
    };
    const auto initial = window->GetMetrics();
    const auto coversClient = [&](bool maximized) {
        const auto metrics = window->GetMetrics();
        const auto bounds  = scene->GetBounds();
        const bool sizeMatches =
            maximized ? metrics.pixel_width_ > initial.pixel_width_
                      : metrics.pixel_width_ == initial.pixel_width_ &&
                            metrics.pixel_height_ == initial.pixel_height_;
        XWindowAttributes attributes{};
        if (!sizeMatches || !XGetWindowAttributes(display, native, &attributes) ||
            attributes.map_state != IsViewable || attributes.width != metrics.pixel_width_ ||
            attributes.height != metrics.pixel_height_ || metrics.pixel_width_ < 2 ||
            metrics.pixel_height_ < 2 ||
            std::lround(bounds.width() * metrics.scale_) != metrics.pixel_width_ ||
            std::lround(bounds.height() * metrics.scale_) != metrics.pixel_height_) {
            return false;
        }
        // The far corner lies outside the old client area after maximizing.
        const auto destroy = [](XImage* image) { XDestroyImage(image); };
        const std::unique_ptr<XImage, decltype(destroy)> image(
            XGetImage(
                display, native, attributes.width - 2, attributes.height - 2, 1, 1, AllPlanes,
                ZPixmap),
            destroy);
        if (!image) {
            return false;
        }
        const auto channels = image->red_mask | image->green_mask | image->blue_mask;
        const auto expected = maximized ? image->green_mask : image->red_mask;
        return channels != 0 && (XGetPixel(image.get(), 0, 0) & channels) == expected;
    };
    return hasState(native, above) && window->SetAlwaysOnTop(false) &&
           PumpUntil(*app, [&] { return !hasState(native, above); }) &&
           tool->SetAlwaysOnTop(true) && PumpUntil(*app, [&] { return hasState(panel, above); }) &&
           tool->SetAlwaysOnTop(false) && PumpUntil(*app, [&] { return !hasState(panel, above); }) &&
           tool->BringToTop() && PumpUntil(*app, [&] { return onTop(panel, native); }) &&
           window->BringToTop() && PumpUntil(*app, [&] { return onTop(native, panel); }) &&
           window->Maximize() &&
           PumpUntil(*app, [&] { return hasState(native, zoom) && coversClient(true); }) &&
           window->Minimize() && PumpUntil(*app, [&] { return window->GetMetrics().pixel_width_ == 0; }) &&
           window->Restore() && PumpUntil(*app, [&] { return window->GetMetrics().pixel_width_ > 0; }) &&
           hasState(native, zoom) && window->Restore() &&
           PumpUntil(*app, [&] { return !hasState(native, zoom) && coversClient(false); }) &&
           window->RequestClose();
}

/**
 * @brief Drive a real X11 borderless edge press and confirm the WM owns both resize and constraints.
 * @return True when the WM grows the resizable window and leaves the fixed window's edge interactive.
 */
bool CheckX11ClientFrameResize() {
    auto app = Application::Create(BackendKind::X11);
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!app || !connection) {
        return false;
    }
    auto* display = connection.get();
    const auto desktop = DefaultRootWindow(display);
    const auto moveResize = XInternAtom(display, "_NET_WM_MOVERESIZE", False);
    XSelectInput(display, desktop, SubstructureNotifyMask);
    XSync(display, False);

    for (const bool resizable : {true, false}) {
        const auto* title = resizable ? "NXR resizable client frame" : "NXR fixed client frame";
        auto window = app->OpenWindow({
            .title_ = title,
            .width_ = 250,
            .height_ = 180,
            .resizable_ = resizable,
            .vsync_ = false,
            .borderless_ = true,
            .draggable_ = false,
            .max_width_ = 292,
            .max_height_ = 218,
            .render_mode_ = RenderMode::CPU,
        });
        auto content = std::make_shared<CanvasView>();
        auto host = ElementHost::Attach(window, content);
        if (!host || !PumpUntil(*app, [&] { return !content->GetBounds().isEmpty(); })) {
            std::cerr << title << " did not finish its initial frame\n";
            return false;
        }
        int primaryPresses = 0;
        content->SetPointerHandler([&](const PointerEvent& event) {
            primaryPresses += event.type_ == PointerEvent::Type::DOWN;
            return true;
        });
        const auto native = FindWindow(display, desktop, title);
        const auto before = window->GetMetrics();
        int rootX = 0;
        int rootY = 0;
        ::Window child = None;
        if (!native || !XTranslateCoordinates(
                display, native, desktop, before.pixel_width_ - 2, before.pixel_height_ - 2,
                &rootX, &rootY, &child)) {
            std::cerr << title << " could not resolve the bottom-right client corner\n";
            return false;
        }
        // Keep the checkpoint after the matching event has been consumed by PumpUntil.
        bool resizeReceived = false;
        const auto receivedResize = [&] {
            XEvent observed{};
            while (!resizeReceived && XCheckTypedEvent(display, ClientMessage, &observed)) {
                if (observed.xclient.window == native && observed.xclient.message_type == moveResize &&
                    observed.xclient.format == 32 &&
                    observed.xclient.data.l[2] == 4) {
                    resizeReceived = true;
                }
            }
            return resizeReceived;
        };
        XTestFakeMotionEvent(display, DefaultScreen(display), rootX, rootY, CurrentTime);
        XTestFakeButtonEvent(display, 1, True, CurrentTime);
        XFlush(display);
        const auto start = resizable
                               ? PumpUntil(*app, receivedResize)
                               : PumpUntil(*app, [&] { return primaryPresses == 1; });
        // Continue the drag while the window manager takes ownership of the pointer asynchronously.
        int dragDistance = 100;
        const auto reachedLimit = start && resizable && PumpUntil(*app, [&] {
            const auto now = window->GetMetrics();
            if (now.pixel_width_ == std::lround(292 * now.scale_) &&
                now.pixel_height_ == std::lround(218 * now.scale_) &&
                std::abs(content->GetBounds().width() - 292) < 1 &&
                std::abs(content->GetBounds().height() - 218) < 1) {
                return true;
            }
            XTestFakeMotionEvent(
                display, DefaultScreen(display), rootX + dragDistance, rootY + dragDistance,
                CurrentTime);
            XFlush(display);
            dragDistance = 201 - dragDistance;
            return false;
        });
        XTestFakeButtonEvent(display, 1, False, CurrentTime);
        XSync(display, False);
        const auto now = window->GetMetrics();
        if (!start || (resizable ? (!reachedLimit || primaryPresses != 0)
                                 : (receivedResize() || now.pixel_width_ != before.pixel_width_ ||
                                    now.pixel_height_ != before.pixel_height_))) {
            std::cerr << title << " received start=" << start << " primary presses="
                      << primaryPresses << " and resized from "
                      << before.pixel_width_ << 'x' << before.pixel_height_ << " to "
                      << now.pixel_width_ << 'x' << now.pixel_height_ << '\n';
            return false;
        }
        window->Close();
    }
    return true;
}

/**
 * @brief Retire the current and next XIDs during a nested pump from a native Present tick.
 * @return True when both removals and a subsequent replacement tick complete safely.
 */
bool CheckX11PresentReentrancy() {
    using namespace std::chrono_literals;
    const auto app = Application::Create(BackendKind::X11);
    if (!app) {
        return false;
    }
    const WindowOptions options{.width_ = 130, .height_ = 100, .render_mode_ = RenderMode::CPU};
    auto                first = app->OpenWindow(options);
    auto                next  = app->OpenWindow(options);
    if (!first || !next || !PumpUntil(*app, [&] {
            return first->GetMetrics().pixel_width_ && next->GetMetrics().pixel_width_;
        })) {
        return false;
    }
    std::shared_ptr<Window> replacement;
    if (!first->RequestVSync([&](Window::Clock::time_point) {
            first->Close();
            next->Close();
            static_cast<void>(app->Pump(0ms));
            first.reset();
            next.reset();
            replacement = app->OpenWindow(options);
        }) ||
        !PumpUntil(*app, [&] { return replacement != nullptr; })) {
        return false;
    }
    std::size_t paced = 0;
    replacement->SetFrameSubmissionCallback(
        [&](const FrameSubmission& frame) { paced += frame.display_paced_; });
    if (!replacement->RequestVSync([](Window::Clock::time_point) {}) ||
        !PumpUntil(*app, [&] { return paced == 1; })) {
        return false;
    }
    replacement->SetVSyncEnabled(false);
    bool tick = false;
    if (!replacement->RequestDisplayTick([&](Window::Clock::time_point) { tick = true; }) ||
        !PumpUntil(*app, [&] { return tick; }) || paced != 1) {
        return false;
    }
    return replacement->RequestDisplayTick([&](Window::Clock::time_point) {
        replacement->RequestFrame();
    }) && PumpUntil(*app, [&] { return paced == 2; });
}

/**
 * @brief Exercise a mapped drawable whose Present clock cannot complete a valid tick.
 * @param rejectRequest True to inject a server error and verify recovery on remap.
 * @return True when the native clock is withdrawn, ordinary frames continue and requested
 * recovery resumes paced frames.
 */
bool CheckX11UnavailablePresentClock(bool rejectRequest) {
    const auto app = Application::Create(BackendKind::X11);
    if (!app) {
        return false;
    }
    const auto title  = "NXR Present availability " + std::to_string(getpid());
    const auto window = app->OpenWindow(
        {.title_       = title,
         .width_       = 130,
         .height_      = 100,
         .vsync_       = false,
         .render_mode_ = RenderMode::CPU});
    if (!window) {
        return false;
    }
    std::size_t submissions = 0;
    bool        paced       = false;
    bool        tick        = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        ++submissions;
        paced |= frame.display_paced_ || frame.display_tick_.has_value();
    });
    if (!PumpUntil(*app, [&] { return submissions != 0; }) || !window->HasVSync() ||
        !window->RequestVSync([&](Window::Clock::time_point) { tick = true; })) {
        return false;
    }
    rejectNextPresentRequest = rejectRequest;
    const auto baseline      = submissions;
    window->SetVSyncEnabled(true);
    window->RequestFrame();
    const bool recoveredPixels =
        PumpUntil(*app, [&] { return !window->HasVSync() && submissions > baseline; });
    const bool faultConsumed = !std::exchange(rejectNextPresentRequest, false);
    if (!recoveredPixels || !faultConsumed) {
        return false;
    }
    const auto afterLoss = submissions;
    window->RequestFrame();
    const bool unpaced =
        !window->RequestDisplayTick([&](Window::Clock::time_point) { tick = true; }) &&
        PumpUntil(*app, [&] { return submissions > afterLoss; }) && !tick && !paced;
    if (!unpaced || !rejectRequest) {
        return unpaced;
    }

    // Unmap and remap through the server to exercise a new native presentation lifecycle.
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!connection) {
        return false;
    }
    auto*      display = connection.get();
    const auto native  = FindWindow(display, DefaultRootWindow(display), title);
    if (native == None) {
        return false;
    }
    XUnmapWindow(display, native);
    XFlush(display);
    if (!PumpUntil(*app, [&] { return window->GetMetrics().pixel_width_ == 0; })) {
        return false;
    }
    XMapWindow(display, native);
    XFlush(display);
    if (!PumpUntil(
            *app, [&] { return window->GetMetrics().pixel_width_ > 0 && window->HasVSync(); })) {
        return false;
    }
    paced = false;
    return window->RequestVSync([&](Window::Clock::time_point) { tick = true; }) &&
           PumpUntil(*app, [&] { return tick && paced; });
}

/**
 * @brief Inspect GPU presentation across resize and live changes to the pacing preference.
 * @return True when the server drawable contains the expected dimensions and colors.
 */
bool CheckX11PresentedPixels() {
    const auto app = Application::Create(BackendKind::X11);
    if (!app) {
        return false;
    }
    const auto title  = "NXR pixel check " + std::to_string(getpid());
    auto       window = app->OpenWindow(
        {.title_ = title, .width_ = 220, .height_ = 180, .render_mode_ = RenderMode::GPU});
    std::string error;
    const auto  root = BuildLayoutXml(
        R"(
        <Flex width="100%" height="100%" background="#0000FF">
          <View height="50%" background="#FF0000"/>
        </Flex>)",
        {},
        error);
    auto host = ElementHost::Attach(window, root);
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!host || !connection) {
        return false;
    }
    WindowMetrics submitted{};
    RenderMode submittedMode = RenderMode::CPU;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (frame.gpu_readback_ == Window::Clock::duration::zero()) {
            submitted = frame.metrics_;
            submittedMode = frame.render_mode_;
        }
    });
    auto*    display = connection.get();
    ::Window native  = None;
    if (!PumpUntil(*app, [&] {
            native = FindWindow(display, DefaultRootWindow(display), title);
            return native != None && submitted.pixel_height_ > 0;
        })) {
        return false;
    }
    const auto verify = [&](int width, int height, bool unpaced = false) {
        return PumpUntil(*app, [&] {
            if (submitted.pixel_width_ != width || submitted.pixel_height_ != height ||
                (!unpaced && submittedMode != RenderMode::GPU)) {
                return false;
            }
            const auto destroy = [](XImage* image) { XDestroyImage(image); };
            const std::unique_ptr<XImage, decltype(destroy)> image(
                XGetImage(display, native, width / 2, 0, 1, height, AllPlanes, ZPixmap), destroy);
            if (!image) {
                return false;
            }
            const auto channels = image->red_mask | image->green_mask | image->blue_mask;
            return channels != 0 &&
                   (XGetPixel(image.get(), 0, height / 4) & channels) == image->red_mask &&
                   (XGetPixel(image.get(), 0, height * 3 / 4) & channels) ==
                       (unpaced ? image->green_mask : image->blue_mask);
        });
    };
    const auto width  = submitted.pixel_width_;
    const auto height = submitted.pixel_height_;
    if (!verify(width, height)) {
        return false;
    }
    const int resizedWidth  = width + 70;
    const int resizedHeight = height + 42;
    XResizeWindow(display, native, resizedWidth, resizedHeight);
    XSync(display, False);
    if (!verify(resizedWidth, resizedHeight)) {
        return false;
    }
    submitted = {};
    window->SetVSyncEnabled(false);
    root->SetBackground(SK_ColorGREEN);
    if (!verify(resizedWidth, resizedHeight, true)) {
        return false;
    }
    submitted = {};
    window->SetVSyncEnabled(true);
    root->SetBackground(SK_ColorBLUE);
    return verify(resizedWidth, resizedHeight);
}

/**
 * @brief Verify transparent CPU and GPU X11 drawables after a client resize.
 * @return True when CPU selection and the GPU default preserve premultiplied ARGB pixels.
 */
bool CheckX11LayeredPixels() {
    const auto app = Application::Create(BackendKind::X11);
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!app || !connection) {
        return false;
    }
    auto* display = connection.get();
    for (const auto mode : {RenderMode::CPU, RenderMode::GPU}) {
        WindowOptions options{
            .title_   = mode == RenderMode::CPU ? "NXR X11 alpha CPU" : "NXR X11 alpha GPU",
            .width_   = 200,
            .height_  = 160,
            .layered_ = true};
        if (mode == RenderMode::CPU) {
            options.render_mode_ = mode;
        }
        auto window = app->OpenWindow(options);
        auto root   = std::make_shared<CanvasView>();
        auto host   = ElementHost::Attach(window, root);
        if (!host) {
            return false;
        }
        root->SetDrawHandler([](SkCanvas& canvas, const SkRect& bounds) {
            SkPaint paint;
            paint.setColor(SkColorSetARGB(128, 255, 0, 0));
            canvas.drawRect(SkRect::MakeXYWH(0, 0, bounds.width(), bounds.height() / 2), paint);
        });
        FrameSubmission frame{};
        window->SetFrameSubmissionCallback(
            [&](const FrameSubmission& submitted) { frame = submitted; });
        const auto native = FindWindow(display, DefaultRootWindow(display), options.title_);
        if (!native) {
            return false;
        }
        const auto verify = [&](int width, int height) {
            return PumpUntil(*app, [&] {
                if (frame.metrics_.pixel_width_ != width ||
                    frame.metrics_.pixel_height_ != height || frame.render_mode_ != mode ||
                    frame.gpu_readback_ != Window::Clock::duration::zero()) {
                    return false;
                }
                const auto destroy = [](XImage* image) { XDestroyImage(image); };
                const std::unique_ptr<XImage, decltype(destroy)> image(
                    XGetImage(display, native, width / 2, 0, 1, height, AllPlanes, ZPixmap),
                    destroy);
                return image && image->depth == 32 &&
                       XGetPixel(image.get(), 0, height / 4) == 0x80800000u &&
                       XGetPixel(image.get(), 0, height * 3 / 4) == 0u;
            });
        };
        if (!PumpUntil(*app, [&] { return window->GetMetrics().pixel_width_ > 0; })) {
            window->SetFrameSubmissionCallback({});
            return false;
        }
        const auto initial = window->GetMetrics();
        const bool first   = verify(initial.pixel_width_, initial.pixel_height_);
        const auto width   = initial.pixel_width_ + 64;
        const auto height  = initial.pixel_height_ + 32;
        XResizeWindow(display, native, width, height);
        XSync(display, False);
        const bool resized = verify(width, height);
        window->SetFrameSubmissionCallback({});
        window->Close();
        if (!first || !resized) {
            std::cerr << options.title_ << ": initial=" << first << ", resized=" << resized << '\n';
            return false;
        }
    }
    return true;
}

/**
 * @brief Measure how many frames a buffered sequence of real X11 resizes and exposures submits.
 * @return True when one final-size frame incorporates the entire burst.
 */
bool CheckX11ResizeBurst() {
    using namespace std::chrono_literals;
    const auto app = Application::Create(BackendKind::X11);
    if (!app) {
        return false;
    }
    const auto title  = "NXR resize burst " + std::to_string(getpid());
    auto       window = app->OpenWindow(
        {.title_ = title, .width_ = 220, .height_ = 180, .render_mode_ = RenderMode::CPU});
    auto       root = std::make_shared<ElementGroup>();
    const auto host = ElementHost::Attach(window, root);
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!host || !connection || !PumpUntil(*app, [&] { return !root->GetBounds().isEmpty(); })) {
        return false;
    }
    auto*      display = connection.get();
    const auto native  = FindWindow(display, DefaultRootWindow(display), title);
    if (native == None) {
        return false;
    }
    const auto start = window->GetMetrics();
    // Settle the map and first surface before counting the resizes.
    XSync(display, False);
    for (int pass = 0; pass < 3; ++pass) {
        if (!app->Pump(0ms)) {
            return false;
        }
    }
    int           frames     = 0;
    bool          allMatched = true;
    constexpr int kResizes   = 12;
    const int     endWidth   = start.pixel_width_ + kResizes * 2;
    const int     endHeight  = start.pixel_height_ + kResizes;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        ++frames;
        allMatched &= frame.metrics_.pixel_width_ == endWidth &&
                      frame.metrics_.pixel_height_ == endHeight &&
                      std::lround(root->GetBounds().width() * start.scale_) == endWidth &&
                      std::lround(root->GetBounds().height() * start.scale_) == endHeight;
    });
    // Act as the WM on a bare server. Use both halves of the 64-bit sync value.
    auto* xcb = XGetXCBConnection(display);
    const auto* sync = xcb_get_extension_data(xcb, &xcb_sync_id);
    xcb_sync_counter_t counter = XCB_NONE;
    XEvent request{};
    if (sync && sync->present) {
        const auto init = xcb_sync_initialize(xcb, XCB_SYNC_MAJOR_VERSION, XCB_SYNC_MINOR_VERSION);
        const std::unique_ptr<xcb_sync_initialize_reply_t, decltype(&std::free)> version(
            xcb_sync_initialize_reply(xcb, init, nullptr), std::free);
        const auto atom = XInternAtom(display, "_NET_WM_SYNC_REQUEST_COUNTER", False);
        const auto query = xcb_get_property(xcb, 0, native, atom, XCB_ATOM_CARDINAL, 0, 1);
        const std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> property(
            xcb_get_property_reply(xcb, query, nullptr), std::free);
        if (!version || !property || property->format != 32 || property->value_len != 1) {
            return false;
        }
        counter = *static_cast<xcb_sync_counter_t*>(xcb_get_property_value(property.get()));
        request.xclient.type = ClientMessage;
        request.xclient.window = native;
        request.xclient.message_type = XInternAtom(display, "WM_PROTOCOLS", False);
        request.xclient.format = 32;
        request.xclient.data.l[0] = XInternAtom(display, "_NET_WM_SYNC_REQUEST", False);
        request.xclient.data.l[3] = 1;
    }
    for (int step = 1; step <= kResizes; ++step) {
        if (counter) {
            request.xclient.data.l[2] = step;
            XSendEvent(display, native, False, NoEventMask, &request);
        }
        const int delta = step % 2 ? -step : step;
        XResizeWindow(display, native, start.pixel_width_ + delta * 2, start.pixel_height_ + delta);
        XClearArea(display, native, 0, 0, 0, 0, True);
    }
    XSync(display, False);
    const bool reached = PumpUntil(*app, [&] {
        const auto metrics = window->GetMetrics();
        return frames > 0 && metrics.pixel_width_ == endWidth && metrics.pixel_height_ == endHeight;
    });
    window->SetFrameSubmissionCallback({});
    std::cout << "X11 resize burst: " << kResizes << " geometry updates, " << frames
              << " frame submissions\n";
    if (counter) {
        const auto query = xcb_sync_query_counter(xcb, counter);
        const std::unique_ptr<xcb_sync_query_counter_reply_t, decltype(&std::free)> reply(
            xcb_sync_query_counter_reply(xcb, query, nullptr), std::free);
        if (!reply || reply->counter_value.hi != 1 || reply->counter_value.lo != kResizes) {
            return false;
        }
    }
    return reached && allMatched && frames == 1;
}

/**
 * @brief Verify live desktop DPI updates without resizing the X11 drawable.
 * @return True when layout, input, screen metrics and size hints follow Xft.dpi.
 */
bool CheckX11DpiChange() {
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!connection) {
        return false;
    }
    auto*      display = connection.get();
    const auto desktop = RootWindow(display, 0);
    Atom           originalType   = None;
    int            originalFormat = 0;
    unsigned long  originalSize   = 0;
    unsigned long  unread         = 0;
    unsigned char* originalBytes = nullptr;
    const auto     status = XGetWindowProperty(
        display, desktop, XA_RESOURCE_MANAGER, 0, 32768, False, XA_STRING,
        &originalType, &originalFormat, &originalSize, &unread, &originalBytes);
    const std::unique_ptr<unsigned char, decltype(&XFree)> original(originalBytes, XFree);
    if (status != Success || unread ||
        (originalType != None && (originalType != XA_STRING || originalFormat != 8))) {
        return false;
    }
    const auto setDpi  = [&](std::string_view resources) {
        XChangeProperty(
            display, desktop, XA_RESOURCE_MANAGER, XA_STRING, 8, PropModeReplace,
            reinterpret_cast<const unsigned char*>(resources.data()), resources.size());
        XSync(display, False);
    };
    const XOS::Common::ScopeExit reset([&]() noexcept {
        if (originalType != None) {
            XChangeProperty(
                display, desktop, XA_RESOURCE_MANAGER, XA_STRING, 8, PropModeReplace,
                original.get(), originalSize);
        } else {
            XDeleteProperty(display, desktop, XA_RESOURCE_MANAGER);
        }
        XSync(display, False);
    });
    setDpi("Xft.dpi: 96\n");

    const auto app = Application::Create(BackendKind::X11);
    if (!app) {
        return false;
    }
    const auto window = app->OpenWindow({
        .title_ = "NXR X11 DPI",
        .width_ = 360,
        .height_ = 270,
        .min_width_ = 120,
        .min_height_ = 100,
        .render_mode_ = RenderMode::CPU,
    });
    if (!window) {
        return false;
    }
    const auto root = std::make_shared<ElementGroup>();
    const auto host = ElementHost::Attach(window, root);
    WindowMetrics frame;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& submission) {
        frame = submission.metrics_;
    });
    const XOS::Common::ScopeExit detach([&]() noexcept { window->SetFrameSubmissionCallback({}); });
    const auto matches = [&](float scale) {
        const auto screens = app->GetScreens();
        return frame.scale_ == scale && frame.pixel_width_ == 360 && frame.pixel_height_ == 270 &&
            root->GetBounds() == SkRect::MakeWH(360 / scale, 270 / scale) && !screens.empty() &&
            std::ranges::all_of(screens, [scale](const Screen& screen) {
                return screen.scale_ == scale;
            });
    };
    if (!host || !PumpUntil(*app, [&] { return matches(1); })) {
        return false;
    }
    const auto native = FindWindow(display, DefaultRootWindow(display), "NXR X11 DPI");
    if (!native) {
        return false;
    }

    setDpi("Xft.dpi: 120\n");
    if (!PumpUntil(*app, [&] { return matches(1.25f); })) {
        return false;
    }
    setDpi("! Xft.dpi: 192\nOtherXft.dpi: 192\nXft.dpi: 144\n");
    XSizeHints hints{};
    long       supplied = 0;
    if (!PumpUntil(*app, [&] { return matches(1.5f); }) ||
        !XGetWMNormalHints(display, native, &hints, &supplied) ||
        !(hints.flags & PMinSize) || hints.min_width != 180 || hints.min_height != 150) {
        return false;
    }
    bool moved = false;
    root->SetPointerHandler([&](const PointerEvent& event) {
        moved |= event.type_ == PointerEvent::Type::MOVE && event.x_ == 60 && event.y_ == 40;
        return false;
    });
    XEvent motion{};
    motion.xmotion.type        = MotionNotify;
    motion.xmotion.display     = display;
    motion.xmotion.window      = native;
    motion.xmotion.root        = DefaultRootWindow(display);
    motion.xmotion.x           = 90;
    motion.xmotion.y           = 60;
    motion.xmotion.same_screen = True;
    if (!XSendEvent(display, native, False, PointerMotionMask, &motion)) {
        return false;
    }
    XSync(display, False);
    if (!PumpUntil(*app, [&] { return moved; })) {
        return false;
    }

    setDpi("Xft.dpi: 192\n");
    if (!PumpUntil(*app, [&] { return matches(2); })) {
        return false;
    }
    XDeleteProperty(display, desktop, XA_RESOURCE_MANAGER);
    XSync(display, False);
    return PumpUntil(*app, [&] { return matches(1); });
}
}

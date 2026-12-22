/**
 * @file win32-pointer.cc
 * @brief Verifies wheel messages, capture cancellation and caption handoff.
 */

#include "ui/backend/application.h"
#include "ui/backend/platform/windows/win32-wheel-settings.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/container/list-view.h"
#include "ui/view/controller/basic/label.h"

#include "../../../common/functional/scope-exit.h"

#include <cmath>
#include <vector>
#include <windowsx.h>

namespace XOS::UI {
namespace {

/**
 * @brief Window property used to recover the temporary caption probe during dispatch.
 */
constexpr auto kDragProbe = L"NXR.Test.NativeDrag";

/**
 * @brief Captures the native handoff before DefWindowProc starts the modal move loop.
 */
struct DragProbe {
    /**
     * @brief Production window procedure for unhandled messages.
     */
    WNDPROC original_ = nullptr;

    /**
     * @brief Screen position carried by the last caption press.
     */
    POINT press_{};

    /**
     * @brief Number of caption presses observed in the window procedure.
     */
    int requests_ = 0;

    /**
     * @brief True when client capture was already released before native handoff.
     */
    bool released_ = false;
};

/**
 * @brief Record a native caption press without entering the actual move loop.
 * @param native Test window.
 * @param message Native message.
 * @param wParam Message parameter containing the hit-test result for a caption press.
 * @param lParam Signed packed screen position for a caption press.
 * @return Native dispatch result or zero after intercepting a move.
 */
LRESULT CALLBACK ObserveCaption(HWND native, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* probe = static_cast<DragProbe*>(GetPropW(native, kDragProbe));
    if (message == WM_NCLBUTTONDOWN && wParam == HTCAPTION) {
        ++probe->requests_;
        probe->press_    = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        probe->released_ = GetCapture() != native;
        return 0;
    }
    return CallWindowProcW(probe->original_, native, message, wParam, lParam);
}

}

/**
 * @brief Exercise wheel routing and cancel or hand off a captured Win32 primary press.
 * @param app Live Win32 test application.
 * @return True for correctly forwarded wheel events and exactly one caption handoff.
 */
bool CheckWin32Pointer(Application& app) {
    using namespace std::chrono_literals;
    const auto window = app.OpenWindow(
        {.title_ = "NXR native pointer check", .vsync_ = false, .render_mode_ = RenderMode::CPU,
         .custom_title_bar_ = true});
    const auto list = std::make_shared<ListView>();
    const auto host = ElementHost::Attach(window, list);
    if (!host ||
        !list->SetItems(
            50000, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {})) {
        return false;
    }
    const XOS::Common::ScopeExit closeWindow([&]() noexcept { window->Close(); });
    const auto                   native   = FindWindowW(nullptr, L"NXR native pointer check");
    const auto                   deadline = Window::Clock::now() + 2s;
    while (list->GetBounds().isEmpty() && Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    if (!native || list->GetBounds().isEmpty()) {
        return false;
    }

    const auto  scale = window->GetMetrics().scale_;
    const POINT client{80, 100};
    auto        screen = client;
    if (!ClientToScreen(native, &screen)) {
        return false;
    }
    const auto                clientParam = MAKELPARAM(client.x, client.y);
    const auto                screenParam = MAKELPARAM(screen.x, screen.y);
    std::vector<PointerEvent> scrolling;
    int                       releases = 0;
    list->SetSmoothScrolling(false);
    list->ScrollTo(1000);
    list->SetPointerHandler([&](const PointerEvent& event) {
        if (event.type_ == PointerEvent::Type::SCROLL) {
            scrolling.push_back(event);
        } else if (event.type_ == PointerEvent::Type::UP) {
            ++releases;
        }
        return false;
    });
    const auto clearHandler =
        XOS::Common::ScopeExit([&]() noexcept { list->SetPointerHandler({}); });
    SendMessageW(native, WM_SETTINGCHANGE, SPI_SETWHEELSCROLLLINES, 0);
    Detail::Win32WheelSettings settings;
    settings.Refresh();
    for (const auto message : {WM_MOUSEWHEEL, WM_MOUSEHWHEEL}) {
        scrolling.clear();
        const auto param = MAKEWPARAM(0, -30);
        const auto expected =
            settings.Translate(message, param, client.x / scale, client.y / scale);
        const auto offset = list->GetScrollOffset();
        SendMessageW(native, message, param, screenParam);
        if (scrolling.size() != static_cast<std::size_t>(expected.has_value())) {
            return false;
        }
        if (expected) {
            const auto& actual    = scrolling.front();
            const auto  predicted = offset + expected->ResolveScrollDistance(
                                                expected->scroll_y_, list->GetBounds().height());
            if (actual.x_ != expected->x_ || actual.y_ != expected->y_ ||
                actual.scroll_x_ != expected->scroll_x_ ||
                actual.scroll_y_ != expected->scroll_y_ ||
                actual.scroll_unit_ != expected->scroll_unit_ ||
                std::abs(list->GetScrollOffset() - predicted) > 0.001) {
                return false;
            }
        }
    }

    DragProbe probe;
    if (!SetPropW(native, kDragProbe, &probe)) {
        return false;
    }
    probe.original_ = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(native, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&ObserveCaption)));
    const XOS::Common::ScopeExit unhook([&]() noexcept {
        if (probe.original_) {
            SetWindowLongPtrW(native, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(probe.original_));
        }
        RemovePropW(native, kDragProbe);
    });
    if (!probe.original_) {
        return false;
    }

    list->SetWindowDrag(true);
    SendMessageW(native, WM_LBUTTONDOWN, MK_LBUTTON, clientParam);
    SendMessageW(native, WM_LBUTTONUP, 0, clientParam);
    if (probe.requests_ != 1 || !probe.released_ || probe.press_.x != screen.x ||
        probe.press_.y != screen.y || releases != 0) {
        return false;
    }
    if (!(GetClassLongPtrW(native, GCL_STYLE) & CS_DBLCLKS)) {
        return false;
    }
    for (bool maximized : {true, false}) {
        SendMessageW(native, WM_LBUTTONDBLCLK, MK_LBUTTON, clientParam);
        SendMessageW(native, WM_LBUTTONUP, 0, clientParam);
        if ((IsZoomed(native) != FALSE) != maximized || GetCapture() == native ||
            probe.requests_ != 1 || releases != 0) {
            return false;
        }
    }
    list->SetWindowDrag(false);
    SendMessageW(native, WM_LBUTTONDOWN, MK_LBUTTON, clientParam);
    SendMessageW(native, WM_CANCELMODE, 0, 0);
    SendMessageW(native, WM_LBUTTONUP, 0, clientParam);
    if (releases != 0 || GetCapture() == native) {
        return false;
    }
    SendMessageW(native, WM_LBUTTONDOWN, MK_LBUTTON, clientParam);
    SendMessageW(native, WM_LBUTTONUP, 0, clientParam);
    SendMessageW(native, WM_LBUTTONDBLCLK, MK_LBUTTON, clientParam);
    SendMessageW(native, WM_LBUTTONUP, 0, clientParam);
    return releases == 2 && !IsZoomed(native) && probe.requests_ == 1 && GetCapture() != native;
}

}

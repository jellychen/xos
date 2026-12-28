/**
 * @file win32-paint.cc
 * @brief Verifies native layout and presentation in the Win32 paint procedure.
 */

#include "ui/backend/application.h"
#include "ui/backend/platform/windows/vertical-blank.h"
#include "ui/backend/platform/windows/win32-frame.h"
#include "../../../components/ui/backend/platform/windows/win32-gpu-renderer.h"
#include "../../../components/ui/backend/platform/windows/win32-window.h"
#include "ui/backend/window-options.h"
#include "ui/builder/layout-builder.h"
#include "ui/view/x/window-controls.h"
#include "ui/renderer/tile/tile-cache.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/canvas.h"

#include "../../../common/functional/scope-exit.h"

#include "include/core/SkCanvas.h"

#include <windows.h>
#include <dwmapi.h>

#include <cmath>
#include <cstdio>
#include <memory>
#include <utility>

namespace XOS::UI {

// A binary region can pass corner/center checks but leaves a staircase.
static bool CheckCornerCoverage() {
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(96, 96));
    if (!surface) return false;
    SkPixmap pixels;
    for (float scale : {1.f, 1.25f, 1.5f, 1.75f, 2.f, 2.5f}) {
        surface->getCanvas()->clear(SK_ColorWHITE);
        const auto outline = SkRRect::MakeRectXY(SkRect::MakeWH(96, 96), 12.f * scale, 12.f * scale);
        Detail::PaintFrameEdge(*surface->getCanvas(), outline, scale, 1.f, true);
        auto coverage = Detail::Win32Frame::Coverage(12.f * scale);
        if (!coverage) return false;
        Detail::Win32Frame::Mask(*surface, *coverage);
        if (!surface->peekPixels(&pixels) || pixels.getColor(48, 48) != SK_ColorWHITE) return false;
        for (int corner = 0; corner < 4; ++corner) {
            int partial = 0;
            for (int y = 0; y < 32; ++y) {
                for (int x = 0; x < 32; ++x) {
                    const auto color = pixels.getColor(corner & 1 ? 95 - x : x, corner & 2 ? 95 - y : y);
                    const auto alpha = SkColorGetA(color);
                    if (!x && !y && alpha) return false;
                    if (alpha >= 128 && (SkColorGetR(color) < 208 || SkColorGetG(color) < 208 ||
                                         SkColorGetB(color) < 208)) return false;
                    if (alpha > 0 && alpha < 255) ++partial;
                }
            }
            if (partial < 8) return false;
        }
    }
    return true;
}

/**
 * @brief Check the compositor and the separate shadow windows across the first draw.
 * @param window Framework window created without a client.
 * @param native HWND of the modal or popup under test.
 * @param app Application that owns the native dispatch loop.
 * @param mode Requested presentation path.
 * @return True when only a completed frame can expose the body and its shadow.
 */
static bool CheckFirstFrame(
    const std::shared_ptr<Window>& window,
    HWND                           native,
    Application&                   app,
    RenderMode                     mode) {
    using namespace std::chrono_literals;

    /*
     * This probe owns only the four shadow strips. No other desktop window may
     * influence the result, even if it is layered or has the same title.
     */
    const auto hasShadow = [native] {
        return !EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND candidate, LPARAM owner) -> BOOL {
                return GetWindow(candidate, GW_OWNER) != reinterpret_cast<HWND>(owner) ||
                       !IsWindowVisible(candidate);
            },
            reinterpret_cast<LPARAM>(native));
    };

    /*
     * Force a composition boundary before sampling the app's own cloak bit.
     * This also covers a slow first draw spanning multiple display refreshes.
     */
    const auto checkCloak = [native](bool hidden) {
        DWORD flags = 0;
        return SUCCEEDED(DwmFlush()) &&
               SUCCEEDED(DwmGetWindowAttribute(native, DWMWA_CLOAKED, &flags, sizeof(flags))) &&
               ((flags & DWM_CLOAKED_APP) != 0) == hidden;
    };
    /*
     * Synchronous initial placement can paint before the client is attached.
     */
    if (!RedrawWindow(native, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW) ||
        !checkCloak(true) || hasShadow()) {
        return false;
    }

    /*
     * Check inside client drawing as well as after the native submit callback.
     */
    bool       drew          = false;
    bool       protectedDraw = false;
    bool       submitted     = false;
    const auto root          = std::make_shared<CanvasView>();
    root->SetDrawHandler([&](SkCanvas& canvas, const SkRect&) {
        if (!drew) {
            protectedDraw = checkCloak(true) && !hasShadow();
            drew          = true;
        }
        canvas.drawColor(SK_ColorBLUE);
    });
    const auto host = ElementHost::Attach(window, root);
    window->SetFrameSubmissionCallback(
        [&](const FrameSubmission& frame) { submitted = frame.render_mode_ == mode && drew; });
    const XOS::Common::ScopeExit detach([&]() noexcept { window->SetFrameSubmissionCallback({}); });

    /*
     * Bound the wait so a permanently hidden or unscheduled first frame fails.
     */
    const auto limit = Window::Clock::now() + 2s;
    while (host && !submitted && Window::Clock::now() < limit && app.Pump(10ms)) {
    }
    return submitted && protectedDraw && IsWindowVisible(native) && checkCloak(false) &&
           hasShadow();
}

/**
 * @brief Exercise both nonactivating dropdowns and owner-modal dialogs.
 * @param app Application managing the windows.
 * @param mode Requested renderer for each auxiliary window.
 * @return True when startup, native policy and owner input restoration agree.
 */
static bool CheckAuxiliaryFrames(Application& app, RenderMode mode) {
    auto owner = app.OpenWindow({.title_ = "NXR popup owner", .render_mode_ = RenderMode::CPU});
    if (!owner) {
        return false;
    }
    const XOS::Common::ScopeExit cleanup([&]() noexcept { owner->Close(); });
    const auto                   parent = FindWindowW(nullptr, L"NXR popup owner");
    if (!parent || owner->GetRole() != WindowRole::NORMAL ||
        (GetWindowLongPtrW(parent, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
        return false;
    }

    /*
     * A standalone borderless utility would otherwise be forced into the taskbar.
     */
    WindowOptions utility{
        .title_       = "NXR explicit tool",
        .width_       = 200,
        .height_      = 108,
        .borderless_  = true,
        .render_mode_ = mode};
    auto       panel = app.OpenWindow(utility.SetRole(WindowRole::TOOL));
    const auto tool  = FindWindowW(nullptr, L"NXR explicit tool");
    const auto flags = GetWindowLongPtrW(tool, GWL_EXSTYLE);
    if (!panel || !tool || panel->GetRole() != WindowRole::TOOL || !(flags & WS_EX_TOOLWINDOW) ||
        (flags & (WS_EX_APPWINDOW | WS_EX_NOACTIVATE)) || !panel->RequestClose() ||
        !app.Pump(std::chrono::milliseconds(0))) {
        return false;
    }
    for (const bool modal : {false, true}) {
        WindowOptions options{
            .title_       = "NXR auxiliary frame",
            .width_       = 180,
            .height_      = 96,
            .resizable_   = false,
            .borderless_  = !modal,
            .modal_       = modal,
            .owner_       = owner,
            .render_mode_ = mode};
        if (!modal) {
            options.popup_placement_ =
                ToolPopupPlacement{SkRect::MakeXYWH(12, 12, 80, 24), SkSize::Make(180, 96)};
        }
        auto popup = app.OpenWindow(options);
        if (!popup) {
            return false;
        }
        const auto hwnd     = FindWindowW(nullptr, L"NXR auxiliary frame");
        const auto style    = GetWindowLongPtrW(hwnd, GWL_STYLE);
        const auto extended = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (!hwnd || GetWindow(hwnd, GW_OWNER) != parent || popup->GetRole() != WindowRole::TOOL ||
            popup->IsFocusable() != modal || !(extended & WS_EX_TOOLWINDOW) ||
            (extended & WS_EX_APPWINDOW) ||
            (style & (WS_CAPTION | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) ||
            !(extended & (mode == RenderMode::CPU ? WS_EX_LAYERED : WS_EX_NOREDIRECTIONBITMAP)) ||
            !!(extended & WS_EX_NOACTIVATE) == modal ||
            popup->GetAppearance().client_title_bar_required_ || popup->Minimize() ||
            popup->Maximize() || owner->IsInputBlocked() != modal) {
            return false;
        }
        if (!CheckFirstFrame(popup, hwnd, app, mode)) {
            return false;
        }
        if (!popup->RequestClose() || !app.Pump(std::chrono::milliseconds(0)) ||
            owner->IsInputBlocked()) {
            return false;
        }
    }
    return true;
}

static bool CheckCaptionPolicy(Application& app) {
    for (unsigned mask = 0; mask < 9; ++mask) {
        const bool close = mask & 1, minimize = mask & 2, maximize = mask & 4;
        const bool resize = mask != 8;
        auto window = app.OpenWindow({.title_ = "NXR caption policy", .width_ = 340, .height_ = 120,
                                      .resizable_ = resize, .closable_ = close,
                                      .minimizable_ = minimize, .maximizable_ = maximize || !resize,
                                      .render_mode_ = RenderMode::CPU, .custom_title_bar_ = true});
        if (!window) return false;
        const XOS::Common::ScopeExit cleanup([&]() noexcept { window->Close(); });
        const auto hwnd = FindWindowW(nullptr, L"NXR caption policy");
        const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        if (!hwnd || !!(style & WS_MINIMIZEBOX) != minimize || !!(style & WS_MAXIMIZEBOX) != maximize ||
            !!(style & WS_THICKFRAME) != resize) return false;
        std::string error;
        auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
            R"(<Flex window-drag="true" flex-direction="row">
                    <Flex id="native-inset"/>
                    <Flex flex-grow="1"/>
                    <Flex id="frame-controls" flex-direction="row" align-self="start"
                          width="138" height="34" flex-shrink="0"/>
                </Flex>)",
            {}, error));
        if (!root) return false;
        WindowControls controls;
        controls.Attach(root);
        controls.Sync(*window, false);
        const auto slot = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("frame-controls"));
        if (!slot || slot->IsVisible() != (close || minimize || maximize)) return false;
        const auto buttons = slot->GetChildren();
        if (buttons.size() != 3 || buttons[0]->IsEnabled() != minimize ||
            buttons[1]->IsEnabled() != maximize || buttons[2]->IsEnabled() != close) return false;
        if (mask == 3 || mask == 7 || mask == 8) {
            // Exercise the complete native message -> element -> system action path.
            auto host = ElementHost::Attach(window, root);
            auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(340, 120));
            if (!host || !surface) return false;
            host->Draw(*surface->getCanvas(), {340, 120, 1, 0});
            const auto doubleClick = [&](int x = 32) {
                const auto scale = window->GetMetrics().scale_;
                const auto point = MAKELPARAM(static_cast<int>(x * scale), static_cast<int>(16 * scale));
                SendMessageW(hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, point);
                SendMessageW(hwnd, WM_LBUTTONUP, 0, point);
            };
            doubleClick(220);
            if (IsZoomed(hwnd) || GetCapture() == hwnd) return false;
            root->SetWindowDrag(false);
            doubleClick();
            if (IsZoomed(hwnd) || GetCapture() == hwnd) return false;
            root->SetWindowDrag(true);
            doubleClick();
            if (!!IsZoomed(hwnd) != maximize || GetCapture() == hwnd) return false;
            if (maximize) {
                doubleClick();
                if (IsZoomed(hwnd) || GetCapture() == hwnd) return false;
            }
        }
        if (!minimize) {
            SendMessageW(hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
            if (IsIconic(hwnd) || window->Minimize()) return false;
        }
        if (!maximize) {
            SendMessageW(hwnd, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
            if (IsZoomed(hwnd) || window->Maximize() ||
                window->PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE)) return false;
        }
        if (!close) {
            SendMessageW(hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
            SendMessageW(hwnd, WM_CLOSE, 0, 0);
            if (window->IsClosed() || window->RequestClose()) return false;
        }
    }
    return true;
}

/**
 * @brief Verify native show state and the topmost style of a Win32 window.
 * @param app Application owning the HWND.
 * @return True when the native window reflects the requested actions.
 */
bool CheckWin32WindowActions(Application& app) {
    {
        auto editor = app.OpenWindow({.title_ = "NXR focus recipient", .width_ = 300, .height_ = 180,
                                      .render_mode_ = RenderMode::CPU});
        if (!editor) return false;
        const XOS::Common::ScopeExit closeEditor([&]() noexcept { editor->Close(); });
        const auto focused = GetFocus();
        const auto active = GetActiveWindow();
        if (!focused || !active || focused != FindWindowW(nullptr, L"NXR focus recipient")) return false;
        auto palette = app.OpenWindow({.title_ = "NXR anchored palette", .width_ = 224, .height_ = 132,
            .borderless_ = true, .render_mode_ = RenderMode::CPU,
            .anchor_ = WindowAnchor::BOTTOM_RIGHT, .focusable_ = false});
        const auto hwnd = FindWindowW(nullptr, L"NXR anchored palette");
        MONITORINFO monitor{sizeof(MONITORINFO)};
        RECT rect{};
        if (!palette || !hwnd || palette->IsFocusable() || palette->HasNativeKeyboardFocus() ||
            palette->PerformFrameAction(WindowFrameAction::ACTIVATE) ||
            GetFocus() != focused || !(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_NOACTIVATE) ||
            SendMessageW(hwnd, WM_MOUSEACTIVATE, 0, 0) != MA_NOACTIVATE ||
            !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor) ||
            !GetWindowRect(hwnd, &rect) || rect.right != monitor.rcWork.right ||
            rect.bottom != monitor.rcWork.bottom) return false;
        const auto& work = monitor.rcWork;
        for (int i = 0; i < 9; ++i) {
            if (!palette->Place(static_cast<WindowAnchor>(i)) || !GetWindowRect(hwnd, &rect) ||
                rect.left != work.left + (work.right - work.left - (rect.right - rect.left)) * (i % 3) / 2 ||
                rect.top != work.top + (work.bottom - work.top - (rect.bottom - rect.top)) * (i / 3) / 2 ||
                GetFocus() != focused) return false;
        }
        int enters = 0, leaves = 0, downs = 0;
        palette->SetPointerHandler([&](Window::PointerPhase phase, const PointerEvent& event) {
            enters += phase == Window::PointerPhase::ENTER;
            leaves += phase == Window::PointerPhase::LEAVE;
            downs += phase == Window::PointerPhase::INPUT && event.type_ == PointerEvent::Type::DOWN;
        });
        SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 10));
        SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(15, 15));
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(15, 15));
        SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(15, 15));
        SendMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
        SendMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(15, 15));
        SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(-1, 15));
        if (palette->IsPointerInside() || GetCapture() == hwnd) return false;
        SendMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
        if (enters != 2 || leaves != 2 || downs != 2 || palette->IsPointerInside() ||
            GetFocus() != focused) return false;
        palette->SetPointerHandler({});
        const auto passive = [&] {
            return GetFocus() == focused && GetActiveWindow() == active &&
                   !palette->HasNativeKeyboardFocus() && editor->HasNativeKeyboardFocus();
        };
        if (!palette->Maximize() || !IsZoomed(hwnd) || !passive() ||
            !palette->Restore() || IsZoomed(hwnd) || !passive() ||
            !palette->Minimize() || !IsIconic(hwnd) || !passive() ||
            !palette->Restore() || IsIconic(hwnd) || !passive()) return false;
        for (const bool zoom : {true, false}) {
            if (!palette->PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE) ||
                !!IsZoomed(hwnd) != zoom || !passive()) return false;
        }
        for (const auto action : {SC_MAXIMIZE, SC_RESTORE, SC_MINIMIZE, SC_RESTORE}) {
            SendMessageW(hwnd, WM_SYSCOMMAND, action, 0);
            if (!passive() || !!IsZoomed(hwnd) != (action == SC_MAXIMIZE) ||
                !!IsIconic(hwnd) != (action == SC_MINIMIZE)) return false;
        }
        palette->Close();
    }
    if (!CheckCornerCoverage() || !CheckCaptionPolicy(app) || !CheckAuxiliaryFrames(app, RenderMode::CPU)) return false;
    auto window = app.OpenWindow({.title_ = "NXR Win32 frame actions", .always_on_top_ = true});
    const auto native  = FindWindowW(nullptr, L"NXR Win32 frame actions");
    const auto topmost = [native] {
        return (GetWindowLongPtrW(native, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    };
    if (!window || !native) return false;
    const auto root = std::make_shared<ElementGroup>();
    auto child = std::make_shared<ElementGroup>();
    child->SetTileCaching(true);
    if (!child->SetSize({96, 64}) || !root->AddChild(child)) return false;
    auto host = ElementHost::Attach(window, root);
    auto raster = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(128, 96));
    if (!host || !raster) return false;
    const auto warm = [&] { host->Draw(*raster->getCanvas(), {128, 96, 1, 0}); };
    warm();
    if (!root->ReleaseTileCaches() || root->ReleaseTileCaches()) return false;
    warm();
    const bool valid = topmost() && window->SetAlwaysOnTop(false) &&
                       !topmost() && window->BringToTop() && window->Minimize() &&
                       IsIconic(native) && !root->ReleaseTileCaches() && window->Restore() && !IsIconic(native) &&
                       window->Maximize() && IsZoomed(native) && window->Restore() &&
                       !IsZoomed(native) &&
                       window->PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE) &&
                       IsZoomed(native) &&
                       window->PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE) &&
                       !IsZoomed(native);
    warm();
    const auto restored = root->ReleaseTileCaches();
    warm();
    if (!window->PerformFrameAction(WindowFrameAction::HIDE) || IsWindowVisible(native) ||
        root->ReleaseTileCaches() || !window->Restore()) return false;
    warm();
    if (!window->RequestClose() || !valid || !restored) return false;
    // RequestClose marks the window. Native teardown follows at the dispatch boundary.
    static_cast<void>(app.Pump(std::chrono::milliseconds(0)));
    return !IsWindow(native) && !root->ReleaseTileCaches();
}

/**
 * @brief Check that native DWM materials coexist with window chrome and client submission.
 * @param app Application owning the native desktop handle.
 * @return True when the OS installs both materials or uses ordinary frames on older versions.
 */
bool CheckWin32Backdrops(Application& app) {
    using namespace std::chrono_literals;
    // Retained CPU damage must be merged, and a full repaint must take precedence.
    {
        auto probe = app.OpenWindow({.title_ = "NXR retained paint", .width_ = 250, .height_ = 150,
                                     .layered_ = true, .render_mode_ = RenderMode::CPU});
        if (!probe) return false;
        auto host = ElementHost::Attach(probe, std::make_shared<CanvasView>());
        int frames = 0;
        SkIRect bounds{};
        probe->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            ++frames;
            bounds = frame.paint_bounds_;
        });
        const XOS::Common::ScopeExit cleanup([&]() noexcept {
            probe->SetFrameSubmissionCallback({});
            probe->Close();
        });
        const auto wait = [&](int before) {
            auto end = Window::Clock::now() + 2s;
            while (frames == before && Window::Clock::now() < end && app.Pump(10ms)) {}
            return frames > before;
        };
        if (!host || !wait(0) || probe->SetGlassOptions({})) return false;
        const auto full = bounds;
        const auto metrics = probe->GetMetrics();
        int before = frames;
        probe->RequestFrameRegion(SkRect::MakeXYWH(10, 15, 10, 10));
        probe->RequestFrameRegion(SkRect::MakeXYWH(50, 30, 10, 10));
        if (!wait(before) || bounds.width() >= full.width() / 2 ||
            !bounds.contains(SkRect::MakeLTRB(10 * metrics.GetPixelScaleX(), 15 * metrics.GetPixelScaleY(),
                                              60 * metrics.GetPixelScaleX(), 40 * metrics.GetPixelScaleY()).roundOut())) {
            return false;
        }
        before = frames;
        probe->RequestFrameRegion(SkRect::MakeWH(20, 20));
        probe->RequestFrame();
        probe->RequestFrameRegion(SkRect::MakeWH(2, 2));
        if (!wait(before) || bounds != full) return false;
    }
    {
        auto glass = app.OpenWindow({.title_ = "NXR glass options", .width_ = 250, .height_ = 150,
                                     .backdrop_ = WindowBackdrop::GLASS});
        if (!glass) return false;
        const XOS::Common::ScopeExit cleanup([&]() noexcept { glass->Close(); });
        const auto initial = glass->GetBackdropState();
        WindowGlassOptions options{.enabled_ = false, .tint_ = 0x80909090u};
        if (!glass->SetGlassOptions(options) || glass->GetGlassOptions() != options ||
            !glass->GetBackdropState().suppressed_ || !glass->SetGlassOptions({}) ||
            initial.provider_ != glass->GetBackdropState().provider_ ||
            initial.suppressed_ != glass->GetBackdropState().suppressed_) return false;
    }
    constexpr DWORD kSystemBackdrop = 38;
    const auto verify = [&](const WindowOptions& options, const wchar_t* title, DWORD material) {
        const auto window = app.OpenWindow(options);
        const auto native = FindWindowW(nullptr, title);
        const auto root = std::make_shared<CanvasView>();
        const auto host = ElementHost::Attach(window, root);
        if (!host || !native) {
            return false;
        }
        const auto style = GetWindowLongPtrW(native, GWL_STYLE);
        const auto extended = GetWindowLongPtrW(native, GWL_EXSTYLE);
        DWORD actual = 0;
        const bool supportsMaterial = SUCCEEDED(
            DwmGetWindowAttribute(native, kSystemBackdrop, &actual, sizeof(actual)));
        const auto state = window->GetBackdropState();
        if (state.requested_ != options.backdrop_ || state.effective_ != window->GetBackdrop() ||
            state.provider_ != (supportsMaterial ? WindowBackdropProvider::DWM : WindowBackdropProvider::NONE) ||
            state.transparent_ != supportsMaterial || state.IsFallback() == supportsMaterial ||
            (style & WS_CAPTION) != WS_CAPTION || (extended & WS_EX_LAYERED) ||
            (supportsMaterial ? (actual != material || window->GetBackdrop() != options.backdrop_) :
                                window->GetBackdrop() != WindowBackdrop::NONE)) {
            return false;
        }
        WindowMetrics rendered;
        bool correctMode = true;
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            rendered = frame.metrics_;
            RECT client{};
            correctMode &= GetClientRect(native, &client) && rendered.pixel_width_ == client.right &&
                           rendered.pixel_height_ == client.bottom && rendered.MatchesFrame(window->GetMetrics());
            correctMode &= frame.gpu_readback_ == Window::Clock::duration::zero() &&
                           (options.render_mode_ != RenderMode::CPU || frame.render_mode_ == RenderMode::CPU);
        });
        const XOS::Common::ScopeExit close([&]() noexcept {
            window->SetFrameSubmissionCallback({});
            window->Close();
        });
        const auto waitForResize = [&](int previousWidth) {
            const auto deadline = Window::Clock::now() + 2s;
            while ((rendered.pixel_width_ <= 0 || rendered.pixel_width_ == previousWidth) &&
                   Window::Clock::now() < deadline && app.Pump(15ms)) {
            }
            return rendered.pixel_width_ > 0 && rendered.pixel_width_ != previousWidth;
        };
        if (!waitForResize(0)) {
            return false;
        }
        const auto width = rendered.pixel_width_;
        if (!window->Maximize() || !waitForResize(width)) return false;
        const auto maximizedWidth = rendered.pixel_width_;
        return window->Restore() && waitForResize(maximizedWidth) &&
               rendered.pixel_width_ == width && correctMode;
    };
    return verify({.title_ = "NXR Win32 Mica", .width_ = 250, .height_ = 150,
                   .render_mode_ = RenderMode::CPU, .backdrop_ = WindowBackdrop::WINDOW},
                  L"NXR Win32 Mica", 2) &&
           verify({.title_ = "NXR Win32 Acrylic", .width_ = 250, .height_ = 150,
                   .backdrop_ = WindowBackdrop::TRANSIENT}, L"NXR Win32 Acrylic", 3);
}

namespace {

/**
 * @brief Test-only window property that identifies the paint observer.
 */
constexpr wchar_t kPaintObserver[] = L"NXR.UI.Test.PaintObserver";

/**
 * @brief Tracks whether the original window procedure is dispatching WM_PAINT.
 */
struct PaintObserver {
    /**
     * @brief Original backend procedure restored when the test exits.
     */
    WNDPROC original_ = nullptr;

    /**
     * @brief True while WM_PAINT is on the native procedure's stack.
     */
    bool painting_ = false;

    /**
     * @brief True when the next native wait result should report a display clock failure.
     */
    bool fail_display_tick_ = false;
    bool resize_on_tick_ = false;
    bool resizing_ = false;
};

/**
 * @brief Preserve backend dispatch while recording paint messages.
 * @param window Native test window.
 * @param message Win32 message.
 * @param wParam Message-specific word.
 * @param lParam Message-specific data.
 * @return Result from the backend window procedure.
 */
LRESULT CALLBACK ObservePaint(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto&      observer    = *static_cast<PaintObserver*>(GetPropW(window, kPaintObserver));
    const bool wasPainting = observer.painting_;
    observer.painting_     = wasPainting || message == WM_PAINT;
    if (message == Detail::kVerticalBlankResult && lParam && observer.resize_on_tick_) {
        observer.resize_on_tick_ = false;
        observer.resizing_ = true;
        SetWindowPos(window, nullptr, 0, 0, 353, 257, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        observer.resizing_ = false;
    }
    if (message == Detail::kVerticalBlankResult && observer.fail_display_tick_) {
        observer.fail_display_tick_ = false;
        lParam                      = 0;
    }
    const auto result  = CallWindowProcW(observer.original_, window, message, wParam, lParam);
    observer.painting_ = wasPainting;
    return result;
}

/**
 * @brief Exercise normal invalidation and synchronous native geometry painting.
 * @param app Current Win32 application.
 * @param layered True to test a transparent window.
 * @param mode Requested renderer. The opaque GPU test also injects device loss.
 * @return True when Common wakes native dispatch and each frame uses the paint procedure.
 */
bool CheckWindowPaint(Application& app, bool layered, RenderMode mode) {
    using namespace std::chrono_literals;
    const bool  layeredGpu    = layered && mode == RenderMode::GPU;
    const bool  allowRecovery = !layered && mode == RenderMode::GPU;
    // Window retirement is deferred, so successive probes must have distinct titles.
    const auto* title = layered ? "NXR layered paint check"
                               : allowRecovery ? "NXR GPU paint check" : "NXR CPU paint check";
    const auto* nativeTitle = layered ? L"NXR layered paint check"
                                     : allowRecovery ? L"NXR GPU paint check" : L"NXR CPU paint check";
    auto        window      = app.OpenWindow({
                    .title_       = title,
                    .width_       = 320,
                    .height_      = 240,
                    .borderless_  = true,
                    .layered_     = layered,
                    .render_mode_ = mode,
    });
    if (!window) {
        return false;
    }
    const XOS::Common::ScopeExit closeWindow([&]() noexcept { window->Close(); });
    const auto                   native = FindWindowW(nullptr, nativeTitle);
    if (!native || GetWindowThreadProcessId(native, nullptr) != GetCurrentThreadId()) {
        return false;
    }
    PaintObserver observer;
    observer.original_ = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(native, GWLP_WNDPROC));
    if (!observer.original_ || !SetPropW(native, kPaintObserver, &observer)) {
        return false;
    }
    const XOS::Common::ScopeExit restoreProcedure([&]() noexcept {
        SetWindowLongPtrW(native, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(observer.original_));
        RemovePropW(native, kPaintObserver);
    });
    if (!SetWindowLongPtrW(native, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(ObservePaint))) {
        return false;
    }

    Detail::TileCache cache;
    std::size_t       recordings = 0;
    bool              gpuTiles   = false;
    auto              root       = std::make_shared<ElementGroup>();
    auto              child      = std::make_shared<CanvasView>();
    if (layeredGpu) {
        child->SetDrawHandler([&](SkCanvas& canvas, const SkRect& bounds) {
            const auto paint = [&](SkCanvas& recording, std::span<const SkRect>) {
                ++recordings;
                recording.drawColor(SK_ColorRED);
            };
            gpuTiles = cache.Draw(canvas, bounds, 1, paint) && cache.GetResidentTextureCount() != 0;
        });
    } else {
        child->SetBackground(SK_ColorRED);
    }
    if (!child->SetAttribute("width", "50%") || !child->SetAttribute("height", "100%") ||
        !root->AddChild(child)) {
        return false;
    }
    const auto host = ElementHost::Attach(window, root);
    window->SetVSyncEnabled(false);
    std::size_t   submissions = 0;
    std::size_t   pacedFrames = 0;
    bool          paintValid  = true;
    RenderMode    lastMode    = RenderMode::CPU;
    bool          lastPaced   = false;
    WindowMetrics submitted;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        ++submissions;
        pacedFrames += frame.display_paced_;
        lastMode          = frame.render_mode_;
        lastPaced         = frame.display_paced_;
        submitted         = frame.metrics_;
        const auto bounds = child->GetBounds();
        RECT client{};
        paintValid &=
            GetClientRect(native, &client) && submitted.pixel_width_ == client.right &&
            submitted.pixel_height_ == client.bottom && submitted.scale_ == GetDpiForWindow(native) / 96.f &&
            submitted.MatchesFrame(window->GetMetrics()) &&
            observer.painting_ && frame.gpu_readback_ == Window::Clock::duration::zero() &&
            (allowRecovery || lastMode == mode) && (!layeredGpu || gpuTiles) &&
            std::abs(bounds.width() * frame.metrics_.scale_ * 2 - frame.metrics_.pixel_width_) <=
                2 &&
            std::abs(bounds.height() * frame.metrics_.scale_ - frame.metrics_.pixel_height_) <= 2;
    });
    const XOS::Common::ScopeExit detach([&]() noexcept { window->SetFrameSubmissionCallback({}); });

    bool                         timerFired = false;
    const auto                   timer = app.StartTimer(10ms, false, [&] { timerFired = true; });
    const XOS::Common::ScopeExit cancelTimer([&]() noexcept { app.CancelTimer(timer); });
    if (!timer) {
        return false;
    }
    const auto pumpNativeUntil = [&](const auto& ready) {
        const auto limit = Window::Clock::now() + 2s;
        while (!ready() && Window::Clock::now() < limit) {
            if (MsgWaitForMultipleObjectsEx(0, nullptr, 20, QS_ALLINPUT, MWMO_INPUTAVAILABLE) ==
                WAIT_FAILED) {
                return false;
            }
            MSG message{};
            for (int index = 0; index < 64 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);
                 ++index) {
                if (message.message == WM_QUIT) {
                    PostQuitMessage(static_cast<int>(message.wParam));
                    return false;
                }
                DispatchMessageW(&message);
            }
        }
        return ready();
    };
    // Drive only Win32 messages to verify the Common wake also works from a nested host pump.
    if (!host || !pumpNativeUntil([&] { return timerFired && submissions != 0; }) || !paintValid) {
        return false;
    }

    if (layered) {
        const auto style    = GetWindowLongPtrW(native, GWL_EXSTYLE);
        const auto expected = layeredGpu ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED;
        if ((style & (WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED)) != expected) {
            return false;
        }
        if (!layeredGpu && FindWindowExW(native, nullptr, L"NXR.GpuDrawable", nullptr)) {
            return false;
        }
    }
    if (layeredGpu) {
        const auto before = submissions;
        const auto cached = recordings;
        window->RequestFrame();
        if (!cached || !pumpNativeUntil([&] { return submissions > before; }) || !paintValid ||
            recordings != cached) {
            return false;
        }
    }

    const auto drawableCoversClient = [&] {
        const auto drawable = FindWindowExW(native, nullptr, L"NXR.GpuDrawable", nullptr);
        if (!drawable) {
            return true;
        }
        RECT client{};
        RECT backing{};
        return GetClientRect(native, &client) && GetClientRect(drawable, &backing) &&
            EqualRect(&client, &backing);
    };
    for (const auto size : {
             SIZE{470, 315},
             SIZE{380, 270},
             SIZE{520, 340},
             SIZE{320, 240}
    }) {
        const auto before = submissions;
        if (!SetWindowPos(
                native,
                nullptr,
                0,
                0,
                size.cx,
                size.cy,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) ||
            !drawableCoversClient()) {
            return false;
        }
        // Dispatch the geometry paint even when the child covers the host update region.
        if (!RedrawWindow(native, nullptr, nullptr, RDW_UPDATENOW | RDW_NOCHILDREN) ||
            submissions != before + 1 || !paintValid || submitted.pixel_width_ != size.cx ||
            submitted.pixel_height_ != size.cy) {
            return false;
        }
    }

    /*
     * Only opaque DirectComposition windows retain the previous visual.
     */
    const auto& desktop  = static_cast<const Detail::Win32Window&>(*window);
    const bool  composed = !layered && mode == RenderMode::GPU &&
                          !FindWindowExW(native, nullptr, L"NXR.GpuDrawable", nullptr);
    if (desktop.HasResizeBacking() != composed) {
        return false;
    }
    if (composed) {
        /*
         * Simulate delivery of a stale timer from the preceding extent. Then
         * let the real timer retire the backing with no extra application draw.
         */
        const auto before = submissions;
        SendMessageW(native, WM_TIMER, Detail::kResizeBackingTimer, 0);
        if (!desktop.HasResizeBacking() ||
            !pumpNativeUntil([&] { return !desktop.HasResizeBacking(); }) ||
            submissions != before || !paintValid) {
            return false;
        }
        std::puts("PASS DX12 idle resize visual detached without redraw");
    }

    const auto coversClient = [&] {
        RECT client{};
        return GetClientRect(native, &client) && submitted.pixel_width_ == client.right &&
            submitted.pixel_height_ == client.bottom && paintValid && drawableCoversClient();
    };
    if (window->HasVSync()) {
        // Hold the native notification until WM_SIZE has synchronously repainted.
        // The delivery belongs to the resize, never to a second redundant submission.
        const auto before = submissions;
        const auto prior = pacedFrames;
        auto ticks = std::make_shared<int>(0);
        observer.resize_on_tick_ = true;
        if (!window->RequestVSync([ticks, &observer](Window::Clock::time_point) {
                *ticks += observer.resizing_ ? 1 : 100;
            }) || !pumpNativeUntil([&] { return !observer.resize_on_tick_; }) ||
            *ticks != 1 || submissions != before + 1 || pacedFrames != prior + 1 ||
            !lastPaced || !coversClient() || submitted.pixel_width_ != 353 || submitted.pixel_height_ != 257) {
            return false;
        }
    }
    if (!layered) {
        // A draw callback can enter a native resize before the old surface is submitted.
        // Only the replacement frame may be published, with a fresh full-client paint DC.
        bool resizeDuringDraw = true;
        child->SetDrawHandler([&](SkCanvas&, const SkRect&) {
            if (std::exchange(resizeDuringDraw, false)) {
                paintValid &= window->SetClientSize(369, 263);
            }
        });
        const auto before = submissions;
        const bool resized = window->SetClientSize(355, 255);
        child->SetDrawHandler({});
        if (!resized || resizeDuringDraw || submissions != before + 1 || !coversClient() ||
            lastMode != mode ||
            submitted.pixel_width_ != MulDiv(369, GetDpiForWindow(native), 96) ||
            submitted.pixel_height_ != MulDiv(263, GetDpiForWindow(native), 96)) {
            std::fprintf(stderr, "Nested size after draw: %d x %d\n",
                         submitted.pixel_width_, submitted.pixel_height_);
            return false;
        }
    }
    // A custom frame covers the entire HWND, including its resize border.
    const auto dpi = GetDpiForWindow(native);
    if (!window->SetClientSize(347, 251) || !coversClient() ||
        submitted.pixel_width_ != MulDiv(347, dpi, 96) ||
        submitted.pixel_height_ != MulDiv(251, dpi, 96)) {
        return false;
    }
    // Native sizing runs a modal message loop. Do not pump or manually force a
    // paint between positions: each WM_SIZE must already have matching pixels.
    SendMessageW(native, WM_ENTERSIZEMOVE, 0, 0);
    RECT initial{};
    bool tracked = GetWindowRect(native, &initial) != FALSE;
    // Drag the top-left corner in both directions, keeping the opposite corner fixed.
    for (int i = 1; tracked && i <= 32; ++i) {
        const int step = i <= 16 ? i : 32 - i;
        RECT proposed = initial;
        proposed.left += step * 3;
        proposed.top += step * 2;
        SendMessageW(native, WM_SIZING, WMSZ_TOPLEFT, reinterpret_cast<LPARAM>(&proposed));
        const auto before = submissions;
        tracked = SetWindowPos(native, nullptr, proposed.left, proposed.top,
                               proposed.right - proposed.left, proposed.bottom - proposed.top,
                               SWP_NOZORDER | SWP_NOACTIVATE) &&
                  coversClient() && submissions == before + 1 && lastMode == mode;
    }
    for (const auto size : {SIZE{460, 280}, SIZE{284, 215}, SIZE{320, 240}}) {
        RECT proposed{0, 0, size.cx, size.cy};
        SendMessageW(native, WM_SIZING, WMSZ_BOTTOMRIGHT, reinterpret_cast<LPARAM>(&proposed));
        const auto before = submissions;
        if (!SetWindowPos(native, nullptr, 0, 0, size.cx, size.cy,
                          SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) ||
            !coversClient() || submissions != before + 1) {
            tracked = false;
            break;
        }
    }
    SendMessageW(native, WM_EXITSIZEMOVE, 0, 0);
    if (!tracked || !coversClient()) {
        return false;
    }
    if (composed) {
        /*
         * A normal same-size present can retire the old chain immediately.
         */
        const auto before = submissions;
        if (!desktop.HasResizeBacking() ||
            !RedrawWindow(
                native, nullptr, nullptr, RDW_UPDATENOW | RDW_INVALIDATE | RDW_NOCHILDREN) ||
            submissions != before + 1 || desktop.HasResizeBacking() || !coversClient()) {
            return false;
        }
    }
    const auto restoredWidth  = submitted.pixel_width_;
    const auto restoredHeight = submitted.pixel_height_;
    const auto hitCorner = [&](LRESULT expected) {
        RECT frame{};
        return GetWindowRect(native, &frame) &&
               SendMessageW(native, WM_NCHITTEST, 0, MAKELPARAM(frame.left + 1, frame.top + 1)) ==
                   expected;
    };
    if (!hitCorner(HTTOPLEFT) || !window->Maximize() || !IsZoomed(native) ||
        !hitCorner(HTCLIENT) || !drawableCoversClient() ||
        !coversClient() || lastMode != mode ||
        (submitted.pixel_width_ == restoredWidth && submitted.pixel_height_ == restoredHeight)) {
        return false;
    }
    /*
     * Retain warm buffers for a short minimize. A stale timer must not detach
     * the restored visual or bypass the grace period on the next minimize.
     */
    if (composed || (layeredGpu && desktop.HasPresentationBuffers())) {
        if (!desktop.HasPresentationBuffers() || !window->Minimize() || !IsIconic(native) ||
            !window->Restore() || IsIconic(native) || !IsZoomed(native) || !coversClient()) {
            return false;
        }
        SendMessageW(native, WM_TIMER, Detail::kMinimizedBufferTimer, 0);
        if (!desktop.HasPresentationBuffers() || !window->Minimize() || !IsIconic(native)) {
            return false;
        }

        /*
         * Demand deterministic buffer retirement without a paint. Adapter accounting
         * can lag the release and includes unrelated caches, so only report it.
         */
        const auto before = submissions;
        const auto hot    = desktop.GetLocalVideoMemoryBytes();
        SendMessageW(native, WM_TIMER, Detail::kMinimizedBufferTimer, 0);
        if (!desktop.HasPresentationBuffers() ||
            !pumpNativeUntil([&] { return !desktop.HasPresentationBuffers(); }) ||
            desktop.HasResizeBacking() || submissions != before || !IsIconic(native)) {
            return false;
        }
        const auto cold = desktop.GetLocalVideoMemoryBytes();
        if (!window->Restore() || IsIconic(native) || !IsZoomed(native) ||
            !desktop.HasPresentationBuffers() || submissions == before || !coversClient() ||
            lastMode != RenderMode::GPU) {
            return false;
        }
        std::printf("PASS DX12 minimized buffers released and restored, local MiB %.2f -> %.2f\n",
                    hot.value_or(0) / 1048576., cold.value_or(0) / 1048576.);
    }
    if (!window->Restore() || IsZoomed(native) || !hitCorner(HTTOPLEFT) || !drawableCoversClient() ||
        !coversClient() || lastMode != mode || submitted.pixel_width_ != restoredWidth ||
        submitted.pixel_height_ != restoredHeight) {
        return false;
    }
    if (const auto drawable = FindWindowExW(native, nullptr, L"NXR.GpuDrawable", nullptr)) {
        // The last presentation validated the child. An internal paint alone needs no frame.
        constexpr UINT kPaintNow = RDW_UPDATENOW | RDW_NOCHILDREN;
        const auto     before    = submissions;
        if (GetUpdateRect(drawable, nullptr, FALSE) ||
            !RedrawWindow(drawable, nullptr, nullptr, RDW_INTERNALPAINT | kPaintNow) ||
            !RedrawWindow(native, nullptr, nullptr, kPaintNow) || submissions != before) {
            return false;
        }
        // A real child exposure must also republish pixels for a transparent GPU host.
        if (!RedrawWindow(drawable, nullptr, nullptr, RDW_INVALIDATE | kPaintNow) ||
            !pumpNativeUntil([&] { return submissions > before; }) || submissions != before + 1 ||
            !paintValid) {
            return false;
        }
    }
    if (const auto drawable = layered ? nullptr :
            FindWindowExW(native, nullptr, L"NXR.GpuDrawable", nullptr)) {
        // Force loss of an ANGLE or Vulkan drawable without replacing the native host.
        const auto dc      = GetDC(native);
        const bool gdiHost = dc && GetPixelFormat(dc) == 0;
        if (dc) {
            ReleaseDC(native, dc);
        }
        if (!gdiHost || lastMode != RenderMode::GPU || !DestroyWindow(drawable)) {
            return false;
        }
        const auto before = submissions;
        window->RequestFrame();
        const auto fallbackLimit = Window::Clock::now() + 2s;
        while (submissions == before && Window::Clock::now() < fallbackLimit && app.Pump(10ms)) {
        }
        if (submissions == before || !paintValid || !IsWindow(native)) {
            return false;
        }
    }
    if (layeredGpu) {
        const auto before = pacedFrames;
        window->SetVSyncEnabled(true);
        window->RequestFrame();
        if (!window->HasVSync() || !pumpNativeUntil([&] { return pacedFrames > before; }) ||
            !paintValid) {
            return false;
        }
    }
    if (!layered && window->HasVSync()) {
        auto                     lease = std::make_shared<int>(1);
        const std::weak_ptr<int> pending(lease);
        int                      ticks = 0;
        observer.fail_display_tick_    = true;
        if (!window->RequestDisplayTick([lease = std::move(lease),
                                         &ticks](Window::Clock::time_point) { ticks += *lease; }) ||
            !window->RequestVSync([&](Window::Clock::time_point) { ++ticks; })) {
            return false;
        }
        const auto before = submissions;
        window->SetVSyncEnabled(true);
        window->RequestFrame();
        if (!pumpNativeUntil(
                [&] { return !observer.fail_display_tick_ && submissions > before; }) ||
            window->HasVSync() || lastPaced || !paintValid || ticks != 0 || !pending.expired() ||
            window->RequestDisplayTick([](Window::Clock::time_point) {})) {
            return false;
        }

        const auto pacedBefore = pacedFrames;
        SendMessageW(native, WM_DISPLAYCHANGE, 0, 0);
        if (!window->HasVSync() ||
            !window->RequestVSync([&](Window::Clock::time_point) { ++ticks; }) ||
            !pumpNativeUntil([&] { return pacedFrames > pacedBefore; }) || ticks != 1 ||
            !paintValid) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Probe the desktop while a slow client is still painting a resized image.
 * @param app Native desktop application.
 * @return True when all exposed edges are covered before and after submission.
 */
bool CheckWin32ResizeCoverage(Application& app) {
    using namespace std::chrono_literals;
    /*
     * Alternate colors so a stale full-size bitmap cannot satisfy the checks.
     */
    constexpr SkColor kBlue  = 0xff2b93ed;
    constexpr SkColor kGreen = 0xff329254;
    bool              valid  = true;
    for (const auto mode : {RenderMode::CPU, RenderMode::GPU}) {
        const auto window = app.OpenWindow(
            {.title_       = "XOS resize coverage",
             .width_       = 280,
             .height_      = 160,
             .render_mode_ = mode,
             .anchor_      = WindowAnchor::CENTER});
        if (!window) {
            return false;
        }
        const XOS::Common::ScopeExit close([&]() noexcept { window->Close(); });
        const auto                   native = FindWindowW(nullptr, L"XOS resize coverage");
        if (!native || GetWindowThreadProcessId(native, nullptr) != GetCurrentThreadId() ||
            !SetWindowPos(
                native, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE)) {
            return false;
        }

        /*
         * Keep the desktop on the outgoing image for three refreshes while
         * inside Draw. Only sample an unobstructed client on an SDR desktop.
         */
        SkColor    visible = kBlue;
        SkColor    next    = kBlue;
        const auto sample  = [&](const char* stage) {
            RECT  client{};
            POINT origin{};
            if (!GetClientRect(native, &client) || !ClientToScreen(native, &origin) ||
                FAILED(DwmFlush()) || FAILED(DwmFlush()) || FAILED(DwmFlush())) {
                return false;
            }
            const auto dc = GetDC(nullptr);
            if (!dc) {
                return false;
            }
            const XOS::Common::ScopeExit release([&]() noexcept { ReleaseDC(nullptr, dc); });
            const int                    right  = origin.x + client.right - 1;
            const int                    bottom = origin.y + client.bottom - 1;
            const auto                   x      = origin.x + 42;
            const auto                   y      = origin.y + 42;
            if (WindowFromPoint({right, bottom}) != native || WindowFromPoint({x, y}) != native ||
                WindowFromPoint({right, y}) != native || WindowFromPoint({x, bottom}) != native) {
                std::fputs("Resize probe requires an unobstructed desktop.\n", stderr);
                return false;
            }
            const auto edgeX  = GetPixel(dc, right, y);
            const auto edgeY  = GetPixel(dc, x, bottom);
            const auto corner = GetPixel(dc, right, bottom);
            const auto center = GetPixel(dc, x, y);
            std::printf(
                "%s %s %ld x %ld: %06lx %06lx %06lx %06lx\n",
                mode == RenderMode::CPU ? "cpu" : "gpu",
                stage,
                client.right,
                client.bottom,
                center,
                edgeX,
                edgeY,
                corner);
            const auto expected =
                RGB(SkColorGetR(visible), SkColorGetG(visible), SkColorGetB(visible));
            return center == expected && edgeX == center && edgeY == center && corner == center;
        };

        /*
         * Count each client draw and its corresponding native submission.
         */
        bool       probe       = false;
        int        draws       = 0;
        int        submissions = 0;
        const auto root        = std::make_shared<CanvasView>();
        root->SetDrawHandler([&](SkCanvas& canvas, const SkRect&) {
            ++draws;
            if (probe) {
                valid &= sample("during");
            }
            canvas.drawColor(next);
        });
        const auto host = ElementHost::Attach(window, root);
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            ++submissions;
            valid &= frame.render_mode_ == mode;
        });
        const XOS::Common::ScopeExit detach(
            [&]() noexcept { window->SetFrameSubmissionCallback({}); });
        const auto limit = Window::Clock::now() + 2s;
        while (host && !submissions && Window::Clock::now() < limit && app.Pump(10ms)) {
        }
        if (!submissions || !sample("initial")) {
            return false;
        }
        probe = true;
        for (const auto size : {
                 SIZE{290, 171},
                 SIZE{338, 190},
                 SIZE{400, 270},
                 SIZE{310, 270},
                 SIZE{310, 210},
                 SIZE{340, 192},
                 SIZE{280, 160}
        }) {
            const auto before  = submissions;
            const auto painted = draws;
            next               = visible == kBlue ? kGreen : kBlue;
            if (!window->SetClientSize(size.cx, size.cy) || submissions != before + 1 ||
                draws != painted + 1) {
                return false;
            }
            visible = next;
            valid &= sample("after");
        }
        probe = false;
        window->Close();
        static_cast<void>(app.Pump(0ms));
    }
    return valid;
}

/**
 * @brief Exercise opaque CPU and GPU windows and the layered CPU transport.
 * @param app Application driving the native desktop.
 * @return True when all windows lay out and submit from WM_PAINT.
 */
bool CheckWin32Paint(Application& app) {
    return CheckWindowPaint(app, false, RenderMode::CPU) &&
           CheckWindowPaint(app, false, RenderMode::GPU) &&
           CheckWindowPaint(app, true, RenderMode::CPU);
}

/**
 * @brief Validate a transparent window in its explicitly requested renderer.
 * @param app Application driving the native desktop.
 * @param mode Required CPU or GPU frame submission mode.
 * @return True when Win32 paints, resizes and submits using that renderer.
 */
bool CheckWin32LayeredPaint(Application& app, RenderMode mode) {
    return CheckWindowPaint(app, true, mode) && CheckAuxiliaryFrames(app, mode);
}

}

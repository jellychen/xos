/**
 * @file win32-paint.cc
 * @brief Verifies native layout and presentation in the Win32 paint procedure.
 */

#include "ui/backend/application.h"
#include "ui/backend/platform/windows/vertical-blank.h"
#include "ui/backend/window-options.h"
#include "ui/renderer/tile/tile-cache.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/canvas.h"

#include "../../../common/functional/scope-exit.h"

#include "include/core/SkCanvas.h"

#include <windows.h>
#include <dwmapi.h>

#include <cmath>
#include <memory>
#include <utility>

namespace XOS::UI {

/**
 * @brief Verify native show state and the topmost style of a Win32 window.
 * @param app Application owning the HWND.
 * @return True when the native window reflects the requested actions.
 */
bool CheckWin32WindowActions(Application& app) {
    auto window = app.OpenWindow({.title_ = "NXR Win32 frame actions", .always_on_top_ = true});
    const auto native  = FindWindowW(nullptr, L"NXR Win32 frame actions");
    const auto topmost = [native] {
        return (GetWindowLongPtrW(native, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    };
    const bool valid = window && native && topmost() && window->SetAlwaysOnTop(false) &&
                       !topmost() && window->BringToTop() && window->Minimize() &&
                       IsIconic(native) && window->Restore() && !IsIconic(native) &&
                       window->Maximize() && IsZoomed(native) && window->Restore() &&
                       !IsZoomed(native) &&
                       window->PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE) &&
                       IsZoomed(native) &&
                       window->PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE) &&
                       !IsZoomed(native);
    return window && window->RequestClose() && valid;
}

/**
 * @brief Check that native DWM materials coexist with window chrome and client submission.
 * @param app Application owning the native desktop handle.
 * @return True when the OS installs both materials or uses ordinary frames on older versions.
 */
bool CheckWin32Backdrops(Application& app) {
    using namespace std::chrono_literals;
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
        paintValid &=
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
    const auto coversClient = [&] {
        RECT client{};
        return GetClientRect(native, &client) && submitted.pixel_width_ == client.right &&
            submitted.pixel_height_ == client.bottom && paintValid && drawableCoversClient();
    };
    // Native sizing runs a modal message loop. Do not pump or manually force a
    // paint between positions: each WM_SIZE must already have matching pixels.
    SendMessageW(native, WM_ENTERSIZEMOVE, 0, 0);
    bool tracked = true;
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
        !pumpNativeUntil(coversClient) ||
        (submitted.pixel_width_ == restoredWidth && submitted.pixel_height_ == restoredHeight)) {
        return false;
    }
    if (!window->Restore() || IsZoomed(native) || !hitCorner(HTTOPLEFT) || !drawableCoversClient() ||
        !pumpNativeUntil(coversClient) || submitted.pixel_width_ != restoredWidth ||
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
    return CheckWindowPaint(app, true, mode);
}

}

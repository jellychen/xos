/**
 * @file backend.cc
 * @brief Native frame and display operations for windows.
 */

#include "../backend.h"
#include "../../system-support.h"

#include <chrono>
#include <memory>
#include <mutex>

#include <windows.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <shellscalingapi.h>

namespace XOS::Animation {

namespace {

// Cancellation may retire the message window before the worker returns from vblank.
struct FrameWait {
    std::mutex mutex;
    HWND sink = nullptr;
    HMONITOR monitor = nullptr;
};

/**
 * @brief Read native output geometry, mode and effective scale.
 * @param monitor Borrowed monitor handle.
 * @param display Receives the snapshot.
 * @return False if the monitor disappeared.
 */
bool ReadMonitor(HMONITOR monitor, Display& display) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        return false;
    }
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode);
    UINT x = 0, y = 0;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y);
    const auto rect = info.rcMonitor;
    display         = {
        reinterpret_cast<DisplayId>(monitor),
        int(rect.left),
        int(rect.top),
        int(rect.right - rect.left),
        int(rect.bottom - rect.top),
        x / 96.0,
        mode.dmDisplayFrequency > 1 ? double(mode.dmDisplayFrequency) : 0.0,
        (info.dwFlags & MONITORINFOF_PRIMARY) != 0};
    return true;
}

/**
 * @brief Append each live monitor to the caller snapshot.
 * @param monitor Current output.
 * @param context Unused drawing context.
 * @param bounds Unused clip area.
 * @param data Borrowed result vector.
 * @return Continue enumeration.
 */
BOOL CALLBACK Collect(HMONITOR monitor, HDC context, LPRECT bounds, LPARAM data) {
    (void)context;
    (void)bounds;
    Display display;
    if (ReadMonitor(monitor, display)) {
        reinterpret_cast<std::vector<Display>*>(data)->push_back(display);
    }
    return TRUE;
}

/**
 * @brief Return a completed wait to its requesting thread.
 * @param sink Private message window.
 * @param message Native message number.
 * @param high High timestamp bits.
 * @param low Low timestamp bits.
 * @return Native message result.
 */
LRESULT CALLBACK Receive(HWND sink, UINT message, WPARAM high, LPARAM low) {
    if (message == WM_APP || message == WM_APP + 1) {
        const auto ticket = static_cast<Detail::RequestId>(GetWindowLongPtrW(sink, GWLP_USERDATA));
        DestroyWindow(sink);
        if (message != WM_APP) {
            Detail::Fail(ticket);
            return 0;
        }
        Detail::Deliver(ticket, ((std::uint64_t(high) << 32) | std::uint32_t(low)) / 1000.0);
        return 0;
    }
    return DefWindowProcW(sink, message, high, low);
}

/**
 * @brief Block a pool worker until compositor presentation.
 * @param data Owned reference to the outstanding frame wait.
 * @return Worker completion code.
 */
DWORD WINAPI WaitForFrame(void* data) {
    using namespace std::chrono;
    /*
     * Use the output containing this window. The compositor is the fallback for
     * virtual displays and devices without a DXGI output.
     */
    std::unique_ptr<std::shared_ptr<FrameWait>> owner(static_cast<std::shared_ptr<FrameWait>*>(data));
    auto& wait = **owner;
    {
        const std::lock_guard lock(wait.mutex);
        if (!wait.sink) {
            return 0;
        }
    }
    const auto monitor = wait.monitor;
    /*
     * Pool workers can serve successive requests. Keep one output per worker and
     * discard it on adapter changes, monitor switches or failed waits.
     */
    thread_local Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    thread_local Microsoft::WRL::ComPtr<IDXGIOutput>   output;
    thread_local HMONITOR                              previous = nullptr;
    if (factory && !factory->IsCurrent()) {
        output.Reset();
        factory.Reset();
    }
    if (previous != monitor) {
        output.Reset();
        previous = monitor;
    }
    if (!factory) {
        CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    }
    if (factory && !output) {
        /*
         * Enumerate adapters until a matching live output is retained.
         */
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        for (UINT i = 0;
             !output && SUCCEEDED(factory->EnumAdapters(i, adapter.ReleaseAndGetAddressOf()));
             ++i) {
            Microsoft::WRL::ComPtr<IDXGIOutput> candidate;
            for (UINT j = 0; SUCCEEDED(adapter->EnumOutputs(j, candidate.ReleaseAndGetAddressOf()));
                 ++j) {
                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(candidate->GetDesc(&desc)) && desc.Monitor == monitor) {
                    output = candidate;
                    break;
                }
            }
        }
    }
    bool ready = output && SUCCEEDED(output->WaitForVBlank());
    if (!ready) {
        output.Reset();
        ready = SUCCEEDED(DwmFlush());
    }
    const auto time = duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
    /*
     * A saturated message queue can reject a post. SendNotifyMessage is asynchronous
     * across threads and still executes the window procedure on the owning thread.
     */
    const std::lock_guard lock(wait.mutex);
    if (!wait.sink) {
        return 0;
    }
    if (!PostMessageW(
            wait.sink,
            ready ? WM_APP : WM_APP + 1,
            time >> 32,
            static_cast<std::uint32_t>(time))) {
        SendNotifyMessageW(wait.sink, WM_APP + 1, 0, 0);
    }
    return 0;
}
}

/**
 * @brief Find the application window on the UI thread.
 * @param window Receives a borrowed handle valid until native destruction on success.
 * @return OK, NOT_FOUND when no window exists, or UNSUPPORTED.
 */
[[nodiscard]] DisplayStatus GetDefaultWindow(void*& window) {
    window = GetActiveWindow();
    return window ? DisplayStatus::OK : DisplayStatus::NOT_FOUND;
}

/**
 * @brief Snapshot connected displays on the UI thread.
 * @param displays Receives the owned snapshot on success.
 * @return OK, NOT_FOUND for no outputs, or a platform error.
 */
[[nodiscard]] DisplayStatus EnumerateDisplays(std::vector<Display>& displays) {
    displays.clear();
    if (!EnumDisplayMonitors(nullptr, nullptr, Collect, reinterpret_cast<LPARAM>(&displays))) {
        return DisplayStatus::FAILED;
    }
    return displays.empty() ? DisplayStatus::NOT_FOUND : DisplayStatus::OK;
}

/**
 * @brief Resolve the output containing the window on the UI thread.
 * @param display Receives current output properties on success.
 * @param window Borrowed native window or null to query the primary display.
 * @return OK, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus GetWindowDisplay(Display& display, void* window) {
    /*
     * Desktop (0, 0) belongs to the primary monitor even with negative secondary origins.
     */
    if (!window) {
        return ReadMonitor(MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY), display)
                   ? DisplayStatus::OK
                   : DisplayStatus::NOT_FOUND;
    }
    return ReadMonitor(MonitorFromWindow(static_cast<HWND>(window), MONITOR_DEFAULTTONULL), display)
               ? DisplayStatus::OK
               : DisplayStatus::NOT_FOUND;
}

/**
 * @brief Ask the desktop to center a normal window on an output on the UI thread.
 * @param id Current display identifier from EnumerateDisplays.
 * @param window Borrowed native window to move or null for the active application window.
 * @return OK when submitted, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus MoveWindowToDisplay(DisplayId id, void* window) {
    if (!window && GetDefaultWindow(window) != DisplayStatus::OK) {
        return DisplayStatus::NOT_FOUND;
    }
    MONITORINFO info{sizeof(info)};
    RECT        rect{};
    auto        target = static_cast<HWND>(window);
    if (!GetMonitorInfoW(reinterpret_cast<HMONITOR>(id), &info) || !GetWindowRect(target, &rect)) {
        return DisplayStatus::NOT_FOUND;
    }
    const auto area = info.rcWork;
    return SetWindowPos(
               target,
               nullptr,
               (area.left + area.right - rect.right + rect.left) / 2,
               (area.top + area.bottom - rect.bottom + rect.top) / 2,
               0,
               0,
               SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER)
               ? DisplayStatus::OK
               : DisplayStatus::FAILED;
}

/**
 * @brief Report native frame and display capabilities without scheduling work.
 * @return Full, partial or unavailable support in the current build and system.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    BOOL enabled = FALSE;
    return SUCCEEDED(DwmIsCompositionEnabled(&enabled)) && enabled ? SystemSupport::SUPPORTED
                                                                   : SystemSupport::UNSUPPORTED;
}

namespace Detail {

/**
 * @brief Arm one native frame notification on the calling UI thread.
 * @param ticket Unique batch identifier to pass to Deliver asynchronously.
 * @param window Borrowed native window or null for the primary display clock.
 * @return OK when armed or a platform error.
 */
[[nodiscard]] DisplayStatus Schedule(RequestId ticket, void* window) {
    if (window && !IsWindow(static_cast<HWND>(window))) {
        return DisplayStatus::NOT_FOUND;
    }
    BOOL enabled = FALSE;
    if (FAILED(DwmIsCompositionEnabled(&enabled)) || !enabled) {
        return DisplayStatus::UNSUPPORTED;
    }

    /*
     * A message-only window marshals the compositor notification back to the UI loop.
     */
    auto wait = std::make_shared<FrameWait>();
    auto worker = std::make_unique<std::shared_ptr<FrameWait>>(wait);
    SetCancellation(ticket, [wait] {
        HWND sink;
        {
            const std::lock_guard lock(wait->mutex);
            sink = wait->sink;
            wait->sink = nullptr;
        }
        if (sink) {
            DestroyWindow(sink);
        }
    });
    auto sink =
        CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!sink) {
        return DisplayStatus::FAILED;
    }
    wait->sink = sink;
    wait->monitor = window ? MonitorFromWindow(static_cast<HWND>(window), MONITOR_DEFAULTTONEAREST)
                           : MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
    SetLastError(ERROR_SUCCESS);
    SetWindowLongPtrW(sink, GWLP_USERDATA, static_cast<LONG_PTR>(ticket));
    if (GetLastError() != ERROR_SUCCESS ||
        !SetWindowLongPtrW(sink, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Receive)) ||
        !QueueUserWorkItem(WaitForFrame, worker.get(), WT_EXECUTEDEFAULT)) {
        DestroyWindow(sink);
        return DisplayStatus::FAILED;
    }
    worker.release();
    return DisplayStatus::OK;
}

}

}

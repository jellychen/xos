/**
 * @file application.cc
 * @brief Implements the Win32 message pump and monitor enumeration.
 */

#include "../desktop-backend.h"

#include "win32-window.h"

#include "../../../../../common/thread/backend/windows/run-loop.h"

#include <shellscalingapi.h>

#include <exception>
#include <optional>
#include <system_error>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Convert a monitor device name to UTF-8.
 * @param text NUL-terminated UTF-16 device name.
 * @return UTF-8 name, or empty on conversion failure.
 */
std::string GetName(const wchar_t* text) {
    const auto length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1) {
        return {};
    }
    std::string result(length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr);
    result.pop_back();
    return result;
}

/**
 * @brief Copy one monitor mode and effective DPI into the enumeration output.
 * @param handle Monitor returned by Win32.
 * @param dc Optional enumeration device context.
 * @param rect Enumeration rectangle.
 * @param data Borrowed output vector.
 * @return TRUE to continue the enumeration.
 */
BOOL CALLBACK AppendScreen(HMONITOR handle, HDC dc, LPRECT rect, LPARAM data) {
    static_cast<void>(dc);
    static_cast<void>(rect);
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(handle, reinterpret_cast<MONITORINFO*>(&monitor))) {
        return TRUE;
    }
    Screen screen;
    screen.id_     = reinterpret_cast<std::uintptr_t>(handle);
    screen.name_   = GetName(monitor.szDevice);
    screen.x_      = monitor.rcMonitor.left;
    screen.y_      = monitor.rcMonitor.top;
    screen.width_  = monitor.rcMonitor.right - monitor.rcMonitor.left;
    screen.height_ = monitor.rcMonitor.bottom - monitor.rcMonitor.top;

    UINT dpiX = 0;
    UINT dpiY = 0;
    if (SUCCEEDED(GetDpiForMonitor(handle, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX) {
        screen.scale_ = dpiX / 96.f;
    }
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) &&
        mode.dmDisplayFrequency > 1) {
        screen.refresh_hz_ = static_cast<float>(mode.dmDisplayFrequency);
    }
    reinterpret_cast<std::vector<Screen>*>(data)->push_back(std::move(screen));
    return TRUE;
}

/**
 * @brief Binds the UI runtime to the Win32 thread message queue.
 */
class Win32Backend final : public DesktopBackend {
public:

    /**
     * @brief Identify this native backend.
     * @return Win32 backend kind.
     */
    BackendKind GetKind() const noexcept override {
        return BackendKind::WINDOWS;
    }

    /**
     * @brief Enumerate attached desktop monitors.
     * @return Current Win32 monitor snapshots.
     */
    std::vector<Screen> GetScreens() const override {
        std::vector<Screen> screens;
        EnumDisplayMonitors(nullptr, nullptr, AppendScreen, reinterpret_cast<LPARAM>(&screens));
        return screens;
    }

    /**
     * @brief Construct a native Win32 window.
     * @param options Initial client and frame properties.
     * @return Shared window, or null if creation fails.
     */
    std::shared_ptr<Window> OpenWindow(const WindowOptions& options) override {
        auto window = std::make_shared<Win32Window>(options);
        return window->IsValid() ? window : nullptr;
    }

    /**
     * @brief Register the application dispatcher on the Win32 host queue.
     * @param callback Application work dispatcher, or empty during teardown.
     */
    void SetWorkHandler(std::function<void()> callback) override {
        if (!callback) {
            work_ticket_.Cancel();
            work_deadline_.reset();
        }
        work_handler_ = std::move(callback);
    }

    /**
     * @brief Coalesce deadlines through Common's message-only window and native timer.
     * @param due Earliest time the application can dispatch work.
     */
    void ScheduleWork(XOS::Common::Deadline::TimePoint due) noexcept override {
        if (!work_handler_ || work_error_ || (work_deadline_ && *work_deadline_ <= due)) {
            return;
        }
        auto ticket = work_loop_.TryPostCancelableAt(
            XOS::Common::WindowsRunLoop::Task([this] { HandleWork(); }), due);
        if (ticket) {
            work_ticket_.Cancel();
            work_ticket_   = std::move(ticket);
            work_deadline_ = due;
        }
    }

    /**
     * @brief Drive Win32 while Common schedules UI work on the same message queue.
     * @return True after the native loop returns.
     */
    bool RunHostLoop() override {
        host_stopping_ = false;
        while (!host_stopping_ && !native_stopped_) {
            MSG message{};
            if (GetMessageW(&message, nullptr, 0, 0) <= 0) {
                native_stopped_ = true;
                break;
            }
            Dispatch(message);
        }
        return true;
    }

    /**
     * @brief End the owned run when the current native dispatch returns.
     */
    void StopHostLoop() noexcept override {
        host_stopping_ = true;
    }

    /**
     * @brief Wait for Win32 messages and dispatch a limited batch.
     * @param timeout Native event wait budget.
     * @return False once Win32 posts WM_QUIT or its wait fails.
     */
    bool Pump(std::chrono::milliseconds timeout) override {
        if (native_stopped_ || MsgWaitForMultipleObjectsEx(
                0,
                nullptr,
                static_cast<DWORD>(timeout.count()),
                QS_ALLINPUT,
                MWMO_INPUTAVAILABLE) == WAIT_FAILED) {
            native_stopped_ = true;
            return false;
        }
        constexpr int kMaxMessages = 64;
        MSG           message{};
        for (int index = 0;
             index < kMaxMessages && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);
             ++index) {
            if (message.message == WM_QUIT) {
                native_stopped_ = true;
                return false;
            }
            Dispatch(message);
        }
        return true;
    }

private:

    /**
     * @brief Execute the application work scheduled through Common.
     */
    void HandleWork() noexcept {
        work_deadline_.reset();
        try {
            work_handler_();
        } catch (...) {
            work_error_ = std::current_exception();
            StopHostLoop();
        }
    }

    /**
     * @brief Dispatch a Win32 message and surface any retained application exception.
     * @param message Message obtained from this thread's native queue.
     */
    void Dispatch(const MSG& message) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
        if (auto error = std::exchange(work_error_, {})) {
            std::rethrow_exception(std::move(error));
        }
    }

    /**
     * @brief Common's Win32 adapter, with room to replace one outstanding wake.
     */
    XOS::Common::WindowsRunLoop work_loop_{2};

    /**
     * @brief Dispatcher registered by the owning application.
     */
    std::function<void()> work_handler_;

    /**
     * @brief Cancellable application work posted to the native queue.
     */
    XOS::Common::TaskTicket work_ticket_;

    /**
     * @brief Deadline of the outstanding work request.
     */
    std::optional<XOS::Common::Deadline::TimePoint> work_deadline_;

    /**
     * @brief Exception retained until control returns from a native procedure.
     */
    std::exception_ptr work_error_;

    /**
     * @brief True when the application has asked the current owned run to return.
     */
    bool host_stopping_ = false;

    /**
     * @brief True after WM_QUIT or a failed native message wait.
     */
    bool native_stopped_ = false;
};

}

/**
 * @brief Initialize Win32 per-monitor DPI awareness and the native backend.
 * @param kind Requested backend selection.
 * @return Win32 runtime when supported by the host.
 */
std::unique_ptr<DesktopBackend> CreateDesktopBackend(BackendKind kind) {
    if (kind != BackendKind::AUTOMATIC && kind != BackendKind::WINDOWS) {
        return {};
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        return std::make_unique<Win32Backend>();
    } catch (const std::system_error&) {
        return {};
    }
}

}

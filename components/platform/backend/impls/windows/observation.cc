/**
 * @file observation.cc
 * @brief Observes Windows Shell, clock, power, clipboard, and device messages.
 */

#include "observation.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbt.h>
#include <objbase.h>
#include <shlobj.h>

#include <array>
#include <atomic>
#include <future>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

constexpr GUID kPowerSource{
    0x5d3e9a59,
    0xe9d5,
    0x4b00,
    {0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48}
};
constexpr GUID kBatteryPercent{
    0xa7ad8041,
    0xb45a,
    0x4cae,
    {0x87, 0xa3, 0xee, 0xcb, 0xb4, 0x68, 0xa9, 0xe1}
};
constexpr GUID kBatterySaver{
    0xe00958c0,
    0xc213,
    0x4ace,
    {0xac, 0x77, 0xfe, 0xcc, 0xed, 0x2e, 0xee, 0xa5}
};
// Device-interface class for USB devices, independent of their function drivers.
constexpr GUID kUsbInterface{
    0xa5dcbf10,
    0x6530,
    0x11d2,
    {0x90, 0x1f, 0x00, 0xc0, 0x4f, 0xb9, 0x51, 0xed}
};

/**
 * @brief Owns a hidden window and message dispatcher for one subscription.
 */
class WindowsMessageObservation final {
public:

    /**
     * @brief Starts the notification window on its own message thread.
     * @param topic System status topic to inspect or observe.
     * @param signal Callback that wakes the owning event worker.
     * @return The owning observation token, or null if native registration failed.
     */
    static std::shared_ptr<WindowsMessageObservation> Start(
        StatusTopic  topic,
        SignalStatus signal) {
        auto watch = std::make_shared<WindowsMessageObservation>(topic, std::move(signal));
        std::promise<bool> promise;
        auto               ready = promise.get_future();
        watch->thread_ =
            std::thread([instance = watch.get(), promise = std::move(promise)]() mutable {
                instance->Run(promise);
            });
        return ready.get() ? watch : nullptr;
    }

    /**
     * @brief Stores the topic and wake callback before creating the message window.
     * @param topic System status topic to inspect or observe.
     * @param signal Callback that wakes the owning event worker.
     */
    WindowsMessageObservation(StatusTopic topic, SignalStatus signal)
        : topic_(topic), signal_(std::move(signal)) {
    }

    /**
     * @brief Posts a stop message and waits for the native registrations to be released.
     */
    ~WindowsMessageObservation() {
        if (thread_.joinable()) {
            if (const auto window = window_.load()) {
                PostMessageW(window, WM_CLOSE, 0, 0);
            }
            thread_.join();
        }
    }

private:

    static constexpr wchar_t class_name_[]   = L"NXR.Platform.Backend.StatusObserver";
    static constexpr UINT    recycle_notice_ = WM_APP + 47;

    /**
     * @brief Converts relevant Windows messages to status wakeups.
     * @param window Receiving notification window.
     * @param message Windows message identifier.
     * @param word Message-specific value.
     * @param parameter Message-specific data.
     * @return Windows result for the dispatched message.
     */
    static LRESULT CALLBACK
    WindowProcedure(HWND window, UINT message, WPARAM word, LPARAM parameter) {
        if (message == WM_NCCREATE) {
            const auto* created = reinterpret_cast<const CREATESTRUCTW*>(parameter);
            SetWindowLongPtrW(
                window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created->lpCreateParams));
        }
        auto* watch =
            reinterpret_cast<WindowsMessageObservation*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!watch) {
            return DefWindowProcW(window, message, word, parameter);
        }
        switch (message) {
        case WM_CLOSE: PostQuitMessage(0); return 0;
        case WM_CLIPBOARDUPDATE:
            if (watch->topic_ == StatusTopic::CLIPBOARD) {
                watch->signal_(StatusSignal::REFRESH);
            }
            return 0;
        case WM_DEVICECHANGE:
            if ((watch->topic_ == StatusTopic::USB || watch->topic_ == StatusTopic::CAMERAS ||
                 watch->topic_ == StatusTopic::INPUT_DEVICES) &&
                (word == DBT_DEVICEARRIVAL || word == DBT_DEVICEREMOVECOMPLETE ||
                 word == DBT_DEVNODES_CHANGED)) {
                watch->signal_(StatusSignal::REFRESH);
            }
            return TRUE;
        case WM_TIMECHANGE:
            if (watch->topic_ == StatusTopic::CLOCK) {
                watch->signal_(StatusSignal::CLOCK_ADJUSTED);
            }
            return 0;
        case WM_SETTINGCHANGE:
            if (watch->topic_ == StatusTopic::CLOCK) {
                watch->signal_(StatusSignal::REFRESH);
            }
            return 0;
        case WM_DISPLAYCHANGE:
            if (watch->topic_ == StatusTopic::DISPLAY) {
                watch->signal_(StatusSignal::REFRESH);
            }
            return 0;
        case WM_POWERBROADCAST:
            if (watch->topic_ == StatusTopic::POWER &&
                (word == PBT_POWERSETTINGCHANGE || word == PBT_APMPOWERSTATUSCHANGE ||
                 word == PBT_APMRESUMEAUTOMATIC)) {
                watch->signal_(StatusSignal::REFRESH);
            }
            return TRUE;
        case recycle_notice_: {
            PIDLIST_ABSOLUTE* entries      = nullptr;
            LONG              event        = 0;
            const auto        notification = SHChangeNotification_Lock(
                reinterpret_cast<HANDLE>(word), static_cast<DWORD>(parameter), &entries, &event);
            if (notification) {
                SHChangeNotification_Unlock(notification);
                watch->signal_(StatusSignal::REFRESH);
            }
            return 0;
        }
        default: return DefWindowProcW(window, message, word, parameter);
        }
    }

    /**
     * @brief Owns message dispatch and native registration on the observer thread.
     * @param ready Receives whether this topic's window and registration are ready.
     */
    void Run(std::promise<bool>& ready) {
        const HRESULT com    = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const HMODULE module = GetModuleHandleW(nullptr);
        WNDCLASSW     windowClass{};
        windowClass.lpfnWndProc   = &WindowProcedure;
        windowClass.hInstance     = module;
        windowClass.lpszClassName = class_name_;
        if (!RegisterClassW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            ready.set_value(false);
            if (SUCCEEDED(com)) {
                CoUninitialize();
            }
            return;
        }
        const auto hwnd = CreateWindowExW(
            WS_EX_TOOLWINDOW,
            class_name_,
            L"",
            WS_POPUP,
            0,
            0,
            0,
            0,
            nullptr,
            nullptr,
            module,
            this);
        ULONG                       recycle = 0;
        std::array<HPOWERNOTIFY, 3> power{};
        if (hwnd && topic_ == StatusTopic::TRASH) {
            PIDLIST_ABSOLUTE folder = nullptr;
            if (SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, 0, nullptr, &folder)) &&
                folder) {
                SHChangeNotifyEntry entry{folder, TRUE};
                recycle = SHChangeNotifyRegister(
                    hwnd,
                    SHCNRF_ShellLevel | SHCNRF_InterruptLevel | SHCNRF_NewDelivery,
                    SHCNE_ALLEVENTS,
                    recycle_notice_,
                    1,
                    &entry);
                CoTaskMemFree(folder);
            }
        }
        if (hwnd && topic_ == StatusTopic::POWER) {
            power = {
                RegisterPowerSettingNotification(hwnd, &kPowerSource, DEVICE_NOTIFY_WINDOW_HANDLE),
                RegisterPowerSettingNotification(
                    hwnd, &kBatteryPercent, DEVICE_NOTIFY_WINDOW_HANDLE),
                RegisterPowerSettingNotification(
                    hwnd, &kBatterySaver, DEVICE_NOTIFY_WINDOW_HANDLE)};
        }
        const bool clipboard =
            hwnd && topic_ == StatusTopic::CLIPBOARD && AddClipboardFormatListener(hwnd);
        const bool watchesDevices = topic_ == StatusTopic::USB || topic_ == StatusTopic::CAMERAS ||
                                   topic_ == StatusTopic::INPUT_DEVICES;
        HDEVNOTIFY devices = nullptr;
        if (hwnd && watchesDevices) {
            DEV_BROADCAST_DEVICEINTERFACE_W filter{};
            filter.dbcc_size       = sizeof(filter);
            filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
            filter.dbcc_classguid  = kUsbInterface;
            const DWORD flags = DEVICE_NOTIFY_WINDOW_HANDLE |
                                (topic_ == StatusTopic::USB ? 0 : DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);
            devices = RegisterDeviceNotificationW(hwnd, &filter, flags);
        }
        const bool configured = hwnd && (topic_ != StatusTopic::TRASH || recycle) &&
                                (topic_ != StatusTopic::CLIPBOARD || clipboard) &&
                                (!watchesDevices || devices);
        if (configured) {
            window_.store(hwnd);
        }
        ready.set_value(configured);
        if (configured) {
            MSG message{};
            while (GetMessageW(&message, nullptr, 0, 0) > 0) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        window_.store(nullptr);
        if (recycle) {
            SHChangeNotifyDeregister(recycle);
        }
        if (clipboard) {
            RemoveClipboardFormatListener(hwnd);
        }
        if (devices) {
            UnregisterDeviceNotification(devices);
        }
        for (const auto notification : power) {
            if (notification) {
                UnregisterPowerSettingNotification(notification);
            }
        }
        if (hwnd) {
            DestroyWindow(hwnd);
        }
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
    }

    StatusTopic       topic_;
    SignalStatus      signal_;
    std::atomic<HWND> window_{nullptr};
    std::thread       thread_;
};

}  // namespace

/**
 * @brief Registers a hidden message window for native status messages.
 * @param topic Status topic to observe.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsMessages(StatusTopic topic, SignalStatus signal) {
    auto watch = WindowsMessageObservation::Start(topic, std::move(signal));
    return watch ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)}
                 : NativeObservation{};
}

}  // namespace XOS::Platform::Internal

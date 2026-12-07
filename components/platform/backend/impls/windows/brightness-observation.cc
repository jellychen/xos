/**
 * @file brightness-observation.cc
 * @brief Reads monitor brightness and observes WMI brightness events.
 */

#include "observation.h"
#include "monitor-provider.h"
#include "com-pointer.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <future>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Extracts the active display brightness percentage from a WMI query row.
 * @param row Borrowed WMI record containing the requested property.
 * @return The brightness percentage when WMI returns a valid value.
 */
std::optional<int> MonitorPercent(IWbemClassObject* row) {
    VARIANT value;
    VariantInit(&value);
    std::optional<int> percent;
    if (SUCCEEDED(row->Get(L"CurrentBrightness", 0, &value, nullptr, nullptr))) {
        if (value.vt == VT_UI1) {
            percent = ValidPercent(value.bVal);
        } else if (value.vt == VT_I4) {
            percent = ValidPercent(value.lVal);
        }
    }
    VariantClear(&value);
    return percent;
}

/**
 * @brief Owns the worker that reads WMI brightness event notifications.
 */
class BrightnessObservation final {
public:

    /**
     * @brief Stores the worker wake callback before subscribing to WMI events.
     * @param signal Callback that wakes the owning event worker.
     */
    explicit BrightnessObservation(SignalStatus signal) : signal_(std::move(signal)) {
    }

    /**
     * @brief Opens the WMI brightness event stream on a dedicated worker.
     * @param signal Callback that wakes the owning event worker.
     * @return The owning observation token, or null if native registration failed.
     */
    static std::shared_ptr<BrightnessObservation> Start(SignalStatus signal) {
        auto               watch = std::make_shared<BrightnessObservation>(std::move(signal));
        std::promise<bool> promise;
        auto               ready = promise.get_future();
        watch->thread_ =
            std::thread([instance = watch.get(), promise = std::move(promise)]() mutable {
                instance->Run(promise);
            });
        return ready.get() ? watch : nullptr;
    }

    /**
     * @brief Stops and joins the WMI worker before releasing its COM enumerator.
     */
    ~BrightnessObservation() {
        stop_.store(true);
        if (thread_.joinable()) {
            thread_.join();
        }
    }

private:

    /**
     * @brief Waits for driver brightness events without blocking the application callback thread.
     * @param ready Promise that receives native setup success or failure.
     */
    void Run(std::promise<bool>& ready) {
        const MonitorProvider            provider;
        ComPointer<IEnumWbemClassObject> events;
        const bool                       configured =
            provider.Query(L"SELECT * FROM WmiMonitorBrightnessEvent", &events.value_, true);
        ready.set_value(configured);
        if (!configured) {
            return;
        }
        while (!stop_.load()) {
            ComPointer<IWbemClassObject> event;
            ULONG                        count = 0;
            const auto status = events.value_->Next(1000, 1, &event.value_, &count);
            if (FAILED(status) || (status == WBEM_S_FALSE && count == 0)) {
                if (!stop_.load()) {
                    signal_(StatusSignal::SOURCE_LOST);
                }
                return;
            }
            if (count != 0 && !stop_.load()) {
                signal_(StatusSignal::REFRESH);
            }
        }
    }

    SignalStatus      signal_;
    std::atomic<bool> stop_{false};
    std::thread       thread_;
};

}  // namespace

/**
 * @brief Reads brightness of an active integrated display through WMI.
 * @return Display brightness snapshot or an error from the WMI provider.
 */
Result<DisplayStatus> ReadWindowsWmiBrightness() {
    const MonitorProvider            provider;
    ComPointer<IEnumWbemClassObject> rows;
    if (!provider.Query(
            L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active = TRUE",
            &rows.value_,
            false)) {
        return Unavailable("Windows WMI does not expose active display brightness");
    }
    ComPointer<IWbemClassObject> row;
    ULONG                        count = 0;
    if (FAILED(rows.value_->Next(1000, 1, &row.value_, &count)) || count != 1 || !row.value_) {
        return Unavailable("No active display exposes Windows WMI brightness");
    }
    if (auto level = MonitorPercent(row.value_)) {
        return DisplayStatus{level, std::nullopt, false};
    }
    return Unavailable("Windows WMI did not return an active display brightness level");
}

/**
 * @brief Observes brightness and display changes reported by Windows.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsBrightness(SignalStatus signal) {
    if (auto watch = BrightnessObservation::Start(signal)) {
        return {ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)};
    }
    return ObserveWindowsMessages(StatusTopic::DISPLAY, std::move(signal));
}

}  // namespace XOS::Platform::Internal

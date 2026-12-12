/**
 * @file system-preferences.cc
 * @brief Resolves user preferences and delivers cancellable change notifications.
 */

#include "system-preferences.h"

#include "backend/system-preferences.h"

#ifdef __APPLE__
#include "apple-preferences.h"
#endif

#include "common/functional/scope-exit.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#if defined(__EMSCRIPTEN_PTHREADS__) || \
    (!defined(__EMSCRIPTEN__) && (!defined(__wasi__) || defined(__STDCPP_THREADS__)))
#define NXR_OS_HAS_PREFERENCE_MUTEX
#include <condition_variable>
#include <mutex>
#include <thread>
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten/eventloop.h>
#ifdef __EMSCRIPTEN_PTHREADS__
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#endif
#endif

namespace XOS::OS {
namespace {

using RegistrationResult = Result<SystemPreferenceSubscription>;

#ifdef NXR_OS_HAS_PREFERENCE_MUTEX
/**
 * @brief Access the lock shared by both preference channels.
 * @return Lock that outlives subscription handles in static storage.
 */
std::mutex& PreferencesMutex() {
    static auto* const mutex = new std::mutex;
    return *mutex;
}

/**
 * @brief Access the notification used to wait for an individual callback to finish.
 * @return Condition variable that outlives subscription handles in static storage.
 */
std::condition_variable& CallbackFinished() {
    static auto* const finished = new std::condition_variable;
    return *finished;
}
#endif

/**
 * @brief Perform a short state operation while holding the preferences lock.
 * @tparam Operation Operation that neither queries the system nor invokes a consumer.
 * @param operation State operation to execute.
 * @return Result of the operation.
 */
template <class Operation>
decltype(auto) WithPreferencesLock(Operation&& operation) {
#ifdef NXR_OS_HAS_PREFERENCE_MUTEX
    const std::lock_guard lock(PreferencesMutex());
#endif
    return std::forward<Operation>(operation)();
}

/**
 * @brief Track whether a thread is delivering notifications for the channels.
 * @pre The caller holds the preferences lock.
 * @return Shared delivery flag.
 */
bool& IsDelivering() {
    static bool delivering = false;
    return delivering;
}

/**
 * @brief Owns one observer and its per-registration delivery state.
 * @tparam T Preference value.
 */
template <class T>
struct Watcher {
    /**
     * @brief Consumer, last reported value, and cancellation state.
     */
    std::function<void(const T&)> callback_;
    std::optional<T>              last_;
    bool                          active_ = true;
#ifdef NXR_OS_HAS_PREFERENCE_MUTEX
    /**
     * @brief Thread running this callback, or a default ID when idle.
     */
    std::thread::id delivery_thread_;
#endif
};

template <class T>
using Notification = std::pair<T, std::vector<std::weak_ptr<Watcher<T>>>>;

/**
 * @brief Stores the host value and active registrations for one preference.
 * @tparam T Preference value.
 */
template <class T>
class PreferenceChannel {
public:

    /**
     * @brief Read the current host value or query the native provider without the lock.
     * @param read Native preference reader.
     * @return A snapshot or a provider error.
     */
    Result<T> Read(Result<T> (*read)()) const {
        auto host = WithPreferencesLock([&] { return host_value_; });
        return host ? Result<T>::Success(std::move(*host)) : read();
    }

    /**
     * @brief Register a consumer using a baseline from the current provider.
     * @param callback Owned consumer.
     * @param read Native preference reader.
     * @return Shared registration owned by the subscription handle.
     */
    std::shared_ptr<Watcher<T>> Add(std::function<void(const T&)> callback, Result<T> (*read)()) {
        auto watcher       = std::make_shared<Watcher<T>>();
        watcher->callback_ = std::move(callback);
        for (;;) {
            const auto [revision, host] =
                WithPreferencesLock([&] { return std::pair{revision_, host_value_}; });
            auto baseline = host ? Result<T>::Success(*host) : read();
            if (WithPreferencesLock([&] {
                    // A provider change during the read must become part of the baseline.
                    if (revision != revision_) {
                        return false;
                    }
                    if (baseline) {
                        watcher->last_ = std::move(baseline).GetValue();
                    }
                    watchers_.push_back(watcher);
                    // An observation before registration cannot change the new baseline.
                    ++revision_;
                    if (latest_ != watcher->last_) {
                        latest_.reset();
                    }
                    return true;
                })) {
                return watcher;
            }
        }
    }

    /**
     * @brief Check whether any observers remain.
     * @pre The caller holds the preferences lock.
     * @return True if a registration is active.
     */
    bool HasWatchers() const noexcept {
        return !watchers_.empty();
    }

    /**
     * @brief Check whether active registrations depend on a native provider.
     * @pre The caller holds the preferences lock.
     * @return True when there are observers and no host override.
     */
    bool NeedsPolling() const noexcept {
        return !host_value_ && HasWatchers();
    }

    /**
     * @brief Remove a registration whose owner is still cancelling it.
     * @pre The caller holds the preferences lock and retains the registration.
     * @param watcher Registration to remove from future notifications.
     */
    void Remove(const Watcher<T>& watcher) noexcept {
        std::erase_if(watchers_, [&](const auto& entry) { return entry.get() == &watcher; });
    }

    /**
     * @brief Sample the native provider if it is active and observed.
     * @param read Native preference reader.
     * @return True if the caller owns the queued notification delivery.
     */
    bool Refresh(Result<T> (*read)()) {
        const auto revision = WithPreferencesLock([&]() -> std::optional<std::uint64_t> {
            return NeedsPolling() ? std::optional(revision_) : std::nullopt;
        });
        if (!revision) {
            return false;
        }
        const auto value = read();
        return WithPreferencesLock([&] {
            // Discard the result if a host update or a newer sample intervened.
            if (revision_ == *revision) {
                ++revision_;
                if (value) {
                    return Publish(value.GetValue());
                }
            }
            return false;
        });
    }

    /**
     * @brief Store the host preference or resume the native provider.
     * @param value New host value, or null to restore native reads.
     * @param read Native preference reader.
     * @return Whether the caller owns delivery and whether the host override presence changed.
     */
    std::pair<bool, bool> Update(std::optional<T> value, Result<T> (*read)()) {
        const bool restoreNative            = !value;
        const auto [deliver, demandChanged] = WithPreferencesLock([&] {
            if (value && value == host_value_) {
                return std::pair{false, false};
            }
            const bool changed = host_value_.has_value() != value.has_value();
            bool       claimed = false;
            if (value) {
                claimed = Publish(*value);
            } else {
                // Discard a queued override that the host has withdrawn.
                pending_.reset();
                latest_.reset();
            }
            host_value_ = std::move(value);
            ++revision_;
            return std::pair{claimed, changed};
        });
        return {restoreNative ? Refresh(read) : deliver, demandChanged};
    }

    /**
     * @brief Take the next snapshot for delivery outside the lock.
     * @pre The caller holds the preferences lock.
     * @return Pending preference change and its original registrations.
     */
    std::optional<Notification<T>> TakePending() noexcept {
        return std::exchange(pending_, std::nullopt);
    }

private:

    /**
     * @brief Queue the newest distinct preference and its active registrations.
     * @pre The caller holds the preferences lock.
     * @param value New value reported by the active provider.
     * @return True if the caller claims delivery of the queue.
     */
    bool Publish(const T& value) {
        if (latest_ == value) {
            return false;
        }
        std::optional<T> latest(value);
        if (HasWatchers()) {
            Notification<T> next(
                value, std::vector<std::weak_ptr<Watcher<T>>>(watchers_.begin(), watchers_.end()));
            pending_ = std::move(next);
        }
        latest_ = std::move(latest);
        return pending_.has_value() && !std::exchange(IsDelivering(), true);
    }

    /**
     * @brief Host override, most recent publishable value, and active registrations.
     */
    std::optional<T>                         host_value_;
    std::optional<T>                         latest_;
    std::vector<std::shared_ptr<Watcher<T>>> watchers_;
    /**
     * @brief Coalesced pending change and revision of provider state.
     */
    std::optional<Notification<T>> pending_;
    std::uint64_t                  revision_ = 0;
};

/**
 * @brief Access the shared channel for a preference type.
 * @tparam T Language or theme value.
 * @return Channel that remains available to static subscription handles.
 */
template <class T>
PreferenceChannel<T>& Channel() {
    static auto* const channel = new PreferenceChannel<T>;
    return *channel;
}

/**
 * @brief Deliver a publication without holding the preferences lock during user code.
 * @tparam T Preference value.
 * @param notification Value and observer snapshot from publication time.
 */
template <class T>
void Deliver(const Notification<T>& notification) {
    const auto& [value, watchers] = notification;
    for (const auto& weak : watchers) {
        const auto watcher = weak.lock();
        if (!watcher || !WithPreferencesLock([&] {
                if (!watcher->active_ || watcher->last_ == value) {
                    return false;
                }
                watcher->last_ = value;
#ifdef NXR_OS_HAS_PREFERENCE_MUTEX
                watcher->delivery_thread_ = std::this_thread::get_id();
#endif
                return true;
            })) {
            continue;
        }
#ifdef NXR_OS_HAS_PREFERENCE_MUTEX
        const auto finish = XOS::Common::ScopeExit([&]() noexcept {
            WithPreferencesLock([&] { watcher->delivery_thread_ = {}; });
            CallbackFinished().notify_all();
        });
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
#endif
            watcher->callback_(value);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        } catch (...) {
            // A throwing callback must not interrupt other subscriptions.
        }
#endif
    }
}

/**
 * @brief Serialize delivery and drain any changes queued during callbacks.
 * @pre The caller owns the queued notification delivery.
 */
void DrainNotifications() {
    auto reset = XOS::Common::ScopeExit(
        []() noexcept { WithPreferencesLock([] { IsDelivering() = false; }); });
    for (;;) {
        const auto [language, theme] = WithPreferencesLock([] {
            auto changes = std::pair{
                Channel<std::string>().TakePending(), Channel<SystemTheme>().TakePending()};
            // Release ownership in the same critical section as the empty check.
            if (!changes.first && !changes.second) {
                IsDelivering() = false;
            }
            return changes;
        });
        if (!language && !theme) {
            reset.Release();
            return;
        }
        if (language) {
            Deliver(*language);
        }
        if (theme) {
            Deliver(*theme);
        }
    }
}

/**
 * @brief Refresh native preferences and dispatch changes to active subscriptions.
 */
[[maybe_unused]] void PollPreferences() {
    if (Channel<std::string>().Refresh(Detail::ReadSystemLanguage)) {
        DrainNotifications();
    }
    if (Channel<SystemTheme>().Refresh(Detail::ReadSystemTheme)) {
        DrainNotifications();
    }
}

#ifdef __EMSCRIPTEN__
/**
 * @brief Start or stop the timer on the thread that owns the runtime event loop.
 */
void UpdateBrowserTimer() {
    WithPreferencesLock([] {
        static int timer = 0;
        const bool active =
            Channel<std::string>().NeedsPolling() || Channel<SystemTheme>().NeedsPolling();
        if (active && !timer) {
            timer = emscripten_set_interval([](void*) { PollPreferences(); }, 500, nullptr);
        } else if (!active && timer) {
            emscripten_clear_interval(timer);
            timer = 0;
        }
    });
}

/**
 * @brief Schedule timer ownership changes without blocking a browser worker.
 */
void UpdateBrowserMonitor() {
#ifdef __EMSCRIPTEN_PTHREADS__
    if (!emscripten_is_main_runtime_thread()) {
        static auto* const queue = em_proxying_queue_create();
        if (queue) {
            emscripten_proxy_async(
                queue,
                emscripten_main_runtime_thread_id(),
                [](void*) { UpdateBrowserTimer(); },
                nullptr);
        }
        return;
    }
#endif
    UpdateBrowserTimer();
}
#endif

/**
 * @brief Reconcile timer demand after registrations or provider selection change.
 */
void UpdateMonitorDemand() {
#ifdef NXR_OS_HAS_NATIVE
    WithPreferencesLock([] {
        static bool requested = false;
        const bool  active =
            Channel<std::string>().NeedsPolling() || Channel<SystemTheme>().NeedsPolling();
        if (std::exchange(requested, active) != active) {
            Detail::SetSystemPreferencePolling(active);
        }
    });
#elif defined(__EMSCRIPTEN__)
    UpdateBrowserMonitor();
#endif
}

/**
 * @brief Prevent later delivery and wait only for this registration's active callback.
 * @tparam T Preference value.
 * @param registration Pointer to the owned watcher.
 */
template <class T>
void Cancel(void* registration) noexcept {
    auto& watcher = *static_cast<Watcher<T>*>(registration);
#ifdef NXR_OS_HAS_PREFERENCE_MUTEX
    {
        std::unique_lock lock(PreferencesMutex());
        watcher.active_ = false;
        Channel<T>().Remove(watcher);
        const auto caller = std::this_thread::get_id();
        CallbackFinished().wait(lock, [&] {
            return watcher.delivery_thread_ == std::thread::id{} ||
                   watcher.delivery_thread_ == caller;
        });
    }
#else
    watcher.active_ = false;
    Channel<T>().Remove(watcher);
#endif
    UpdateMonitorDemand();
}

/**
 * @brief Start automatic polling on native targets before exposing a new subscription.
 * @return Success or the worker creation error.
 */
Result<void> StartMonitor() {
#ifdef NXR_OS_HAS_NATIVE
    return Detail::StartSystemPreferenceMonitor(PollPreferences);
#else
    return Result<void>::Success();
#endif
}

}  // namespace

/**
 * @brief Store the registration and its cancellation operation.
 * @param registration Owning pointer to the registered watcher.
 * @param cancel Function that disables the watcher.
 */
SystemPreferenceSubscription::SystemPreferenceSubscription(
    std::shared_ptr<void> registration,
    void (*cancel)(void*) noexcept) noexcept
    : registration_(std::move(registration)), cancel_(cancel) {
}

/**
 * @brief Transfer the registration after cancelling the previous one.
 * @param other Registration to take.
 * @return This subscription.
 */
SystemPreferenceSubscription& SystemPreferenceSubscription::operator=(
    SystemPreferenceSubscription&& other) noexcept {
    if (this != &other) {
        Unsubscribe();
        registration_ = std::move(other.registration_);
        cancel_       = other.cancel_;
    }
    return *this;
}

/**
 * @brief Cancel the owned registration.
 */
SystemPreferenceSubscription::~SystemPreferenceSubscription() {
    Unsubscribe();
}

/**
 * @brief Deactivate the watcher and release ownership.
 */
void SystemPreferenceSubscription::Unsubscribe() noexcept {
    if (auto registration = std::move(registration_)) {
        cancel_(registration.get());
    }
}

/**
 * @brief Return the native system or runtime name.
 * @return Product name or an error.
 */
Result<std::string> GetSystemName() {
    return Detail::ReadSystemName();
}

/**
 * @brief Return the native release identifier.
 * @return Version or an error.
 */
Result<std::string> GetSystemVersion() {
    return Detail::ReadSystemVersion();
}

/**
 * @brief Read the host or native language.
 * @return Display language or an error.
 */
Result<std::string> GetSystemLanguage() {
    return Channel<std::string>().Read(Detail::ReadSystemLanguage);
}

/**
 * @brief Read the host or native appearance.
 * @return Explicit theme or an error.
 */
Result<SystemTheme> GetSystemTheme() {
    return Channel<SystemTheme>().Read(Detail::ReadSystemTheme);
}

/**
 * @brief Register a consumer of subsequent language changes.
 * @param callback Owned notification function.
 * @return Cancelling subscription or an error.
 */
Result<SystemPreferenceSubscription> SubscribeSystemLanguage(
    std::function<void(const std::string&)> callback) {
    if (!callback) {
        return RegistrationResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (auto monitor = StartMonitor(); !monitor) {
        return RegistrationResult::Failure(monitor.GetError());
    }
    auto registration = Channel<std::string>().Add(std::move(callback), Detail::ReadSystemLanguage);
    SystemPreferenceSubscription subscription(std::move(registration), Cancel<std::string>);
    UpdateMonitorDemand();
    return RegistrationResult::Success(std::move(subscription));
}

/**
 * @brief Register a consumer of subsequent theme changes.
 * @param callback Owned notification function.
 * @return Cancelling subscription or an error.
 */
Result<SystemPreferenceSubscription> SubscribeSystemTheme(
    std::function<void(SystemTheme)> callback) {
    if (!callback) {
        return RegistrationResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (auto monitor = StartMonitor(); !monitor) {
        return RegistrationResult::Failure(monitor.GetError());
    }
    auto registration = Channel<SystemTheme>().Add(std::move(callback), Detail::ReadSystemTheme);
    SystemPreferenceSubscription subscription(std::move(registration), Cancel<SystemTheme>);
    UpdateMonitorDemand();
    return RegistrationResult::Success(std::move(subscription));
}

/**
 * @brief Update the authoritative host language.
 * @param language Language tag to copy, or null to restore native reads.
 */
void UpdateSystemLanguage(std::optional<std::string_view> language) {
    const auto [deliver, demandChanged] = Channel<std::string>().Update(
        language && !language->empty() ? std::optional<std::string>(*language) : std::nullopt,
        Detail::ReadSystemLanguage);
    if (demandChanged) {
        UpdateMonitorDemand();
    }
    if (deliver) {
        DrainNotifications();
    }
}

/**
 * @brief Update the authoritative host appearance.
 * @param theme Appearance, or null to restore native reads.
 */
void UpdateSystemTheme(std::optional<SystemTheme> theme) {
    const auto [deliver, demandChanged] =
        Channel<SystemTheme>().Update(theme, Detail::ReadSystemTheme);
    if (demandChanged) {
        UpdateMonitorDemand();
    }
    if (deliver) {
        DrainNotifications();
    }
}

}  // namespace XOS::OS

#ifdef __APPLE__
/**
 * @brief Forward a SwiftUI color scheme to all C++ subscribers.
 * @param dark Whether SwiftUI resolved the dark appearance.
 */
void XOSUpdateSystemDarkMode(bool dark) {
    using XOS::OS::SystemTheme;
    XOS::OS::UpdateSystemTheme(dark ? SystemTheme::DARK : SystemTheme::LIGHT);
}

/**
 * @brief Restore the native theme provider after the host releases its override.
 */
void XOSResetSystemDarkMode() {
    XOS::OS::UpdateSystemTheme(std::nullopt);
}
#endif

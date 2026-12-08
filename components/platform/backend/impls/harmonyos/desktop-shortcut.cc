/**
 * @file desktop-shortcut.cc
 * @brief Routes HarmonyOS home screen requests to the application's ArkTS ability.
 */

#include "host/desktop-shortcut-binding.h"
#include "desktop-shortcut-request.h"
#include "../../backend-internal.h"
#include "../../desktop-shortcut-internal.h"
#include "../../../../../common/uuid/uuid.h"

#include <mutex>
#include <utility>

namespace XOS::Platform {
namespace {

/**
 * @brief Stores the callback registered by the current ability thread.
 */
struct ShortcutHost {
    /**
     * @brief Serializes binding and queue operations from native callers.
     */
    std::mutex mutex_;
    /**
     * @brief Environment that owns the binding and its cleanup hook.
     */
    napi_env env_ = nullptr;
    /**
     * @brief Queues requests on the ability thread while the host is active.
     */
    napi_threadsafe_function dispatch_ = nullptr;
    /**
     * @brief Last capability state supplied by the ArkTS host.
     */
    Availability availability_ = Availability::UNAVAILABLE;
    /**
     * @brief Whether this host has the AppGallery shortcut inventory API.
     */
    bool can_query_ = false;
};

ShortcutHost shortcut_host;

/**
 * @brief Retires the dispatch handle when the ability's environment exits.
 */
void CleanupShortcutHost(void*) {
    std::unique_lock lock(shortcut_host.mutex_);
    const auto       dispatch   = std::exchange(shortcut_host.dispatch_, nullptr);
    shortcut_host.env_          = nullptr;
    shortcut_host.availability_ = Availability::UNAVAILABLE;
    shortcut_host.can_query_    = false;
    lock.unlock();
    if (dispatch) {
        napi_release_threadsafe_function(dispatch, napi_tsfn_abort);
    }
}

/**
 * @brief Delivers the result returned by the ArkTS inventory handler.
 * @param env Live environment holding the native completion function.
 * @param info Completion arguments and request context.
 * @return JavaScript undefined.
 */
napi_value FinishShortcutQuery(napi_env env, napi_callback_info info) {
    std::size_t count = 2;
    napi_value  arguments[2]{};
    void*       data = nullptr;
    if (napi_get_cb_info(env, info, &count, arguments, nullptr, &data) == napi_ok && data) {
        auto&        completion = static_cast<Internal::DesktopShortcutRequest*>(data)->completion_;
        std::int32_t code       = -1;
        bool         present    = false;
        if (count == 2 && napi_get_value_int32(env, arguments[0], &code) == napi_ok && code == 0 &&
            napi_get_value_bool(env, arguments[1], &present) == napi_ok) {
            Internal::CompleteDesktopShortcutPresence(completion, present);
        } else if (code == 801) {
            Internal::CompleteDesktopShortcutPresence(completion, Internal::Unsupported());
        } else {
            Internal::CompleteDesktopShortcutPresence(
                completion,
                Internal::Unavailable("HarmonyOS could not read pinned shortcut records"));
        }
    }
    napi_value result{};
    napi_get_undefined(env, &result);
    return result;
}

/**
 * @brief Cleans up an ArkTS completion function and cancels its unfinished query.
 * @param data Shortcut request adopted by Node-API.
 */
void DisposeShortcutQuery(napi_env, void* data, void*) {
    const std::unique_ptr<Internal::DesktopShortcutRequest> request(
        static_cast<Internal::DesktopShortcutRequest*>(data));
    if (request->completion_) {
        Internal::CompleteDesktopShortcutPresence(
            request->completion_,
            Error{ErrorCode::CANCELLED, "The HarmonyOS shortcut host closed"});
    }
}

/**
 * @brief Delivers or discards a queued request on the registered ability thread.
 * @param env Live Node-API environment, or null during shutdown.
 * @param function ArkTS shortcut handler, or null during shutdown.
 * @param data Transfer-owned shortcut request.
 */
void DispatchShortcut(napi_env env, napi_value function, void*, void* data) {
    std::unique_ptr<Internal::DesktopShortcutRequest> request(
        static_cast<Internal::DesktopShortcutRequest*>(data));
    if (!env || !function) {
        if (request->completion_) {
            Internal::CompleteDesktopShortcutPresence(
                request->completion_,
                Error{ErrorCode::CANCELLED, "The HarmonyOS shortcut host closed"});
        }
        return;
    }
    constexpr XOS::Common::UUID kShortcutNamespace(
        {0x73,
         0x64,
         0xd1,
         0x0e,
         0x01,
         0xfd,
         0x48,
         0x87,
         0x95,
         0xd4,
         0xa1,
         0x2f,
         0xcc,
         0x4c,
         0x52,
         0x02});
    std::array<char, XOS::Common::UUID::text_length_> id{};
    XOS::Common::Uuid5(kShortcutNamespace, request->name_).WriteLowercase(id);
    napi_value arguments[3]{};
    napi_value receiver{};
    if (napi_create_string_utf8(env, request->name_.data(), request->name_.size(), &arguments[0]) !=
            napi_ok ||
        napi_create_string_utf8(env, id.data(), id.size(), &arguments[1]) != napi_ok ||
        napi_get_undefined(env, &receiver) != napi_ok) {
        Internal::CompleteDesktopShortcutPresence(
            request->completion_,
            Internal::Unavailable("HarmonyOS could not dispatch a shortcut request"));
        return;
    }
    if (!request->completion_) {
        napi_call_function(env, receiver, function, 2, arguments, nullptr);
        return;
    }
    if (napi_create_function(env, nullptr, 0, &FinishShortcutQuery, request.get(), &arguments[2]) !=
            napi_ok ||
        napi_add_finalizer(
            env, arguments[2], request.get(), &DisposeShortcutQuery, nullptr, nullptr) != napi_ok) {
        Internal::CompleteDesktopShortcutPresence(
            request->completion_,
            Internal::Unavailable("HarmonyOS could not prepare a shortcut query"));
        return;
    }
    // The callback remains alive through the AppGallery promise and owns the request.
    auto* pending = request.release();
    if (napi_call_function(env, receiver, function, 3, arguments, nullptr) != napi_ok) {
        Internal::CompleteDesktopShortcutPresence(
            pending->completion_,
            Internal::Unavailable("The HarmonyOS shortcut query handler failed"));
    }
}

/**
 * @brief Installs the callback and makes it available to native callers.
 * @param env Owner environment calling the binding.
 * @param function ArkTS function when the requested state is available.
 * @param availability State reported by the ability host.
 * @param canQuery Whether the host exposes the launcher inventory.
 * @return True if the binding was applied.
 */
bool SetShortcutHost(napi_env env, napi_value function, Availability availability, bool canQuery) {
    std::unique_lock lock(shortcut_host.mutex_);
    if (shortcut_host.env_ && shortcut_host.env_ != env) {
        return false;
    }
    if (!shortcut_host.env_) {
        if (napi_add_env_cleanup_hook(env, &CleanupShortcutHost, nullptr) != napi_ok) {
            return false;
        }
        shortcut_host.env_ = env;
    }
    napi_threadsafe_function dispatch = nullptr;
    if (availability == Availability::AVAILABLE) {
        napi_value name{};
        if (napi_create_string_utf8(env, "Platform desktop shortcut", NAPI_AUTO_LENGTH, &name) !=
                napi_ok ||
            napi_create_threadsafe_function(
                env,
                function,
                nullptr,
                name,
                16,
                1,
                nullptr,
                nullptr,
                nullptr,
                &DispatchShortcut,
                &dispatch) != napi_ok) {
            return false;
        }
        if (napi_unref_threadsafe_function(env, dispatch) != napi_ok) {
            napi_release_threadsafe_function(dispatch, napi_tsfn_abort);
            return false;
        }
    }
    const auto previous         = std::exchange(shortcut_host.dispatch_, dispatch);
    shortcut_host.availability_ = availability;
    shortcut_host.can_query_    = canQuery;
    lock.unlock();
    if (previous) {
        napi_release_threadsafe_function(previous, napi_tsfn_abort);
    }
    return true;
}

/**
 * @brief Queues a request without retaining native caller state on the ability thread.
 * @param request Owned creation or presence query payload.
 * @return Success when accepted, or an unsupported or unavailable error.
 */
ActionResult QueueShortcut(std::unique_ptr<Internal::DesktopShortcutRequest> request) {
    std::lock_guard lock(shortcut_host.mutex_);
    if (shortcut_host.availability_ == Availability::UNSUPPORTED ||
        (request->completion_ && shortcut_host.dispatch_ && !shortcut_host.can_query_)) {
        return Internal::Unsupported();
    }
    if (!shortcut_host.dispatch_ ||
        napi_call_threadsafe_function(
            shortcut_host.dispatch_, request.get(), napi_tsfn_nonblocking) != napi_ok) {
        return Internal::Unavailable(
            "The HarmonyOS shortcut host is inactive or its request queue is full");
    }
    static_cast<void>(request.release());
    return std::monostate{};
}

}  // namespace

/**
 * @brief Exposes the host registration callback to the application's Node-API addon.
 * @param env Current ArkTS environment.
 * @param info Callback arguments supplied by the host.
 * @return JavaScript boolean confirming the registration status.
 */
napi_value BindHarmonyDesktopShortcuts(napi_env env, napi_callback_info info) {
    std::size_t    count = 2;
    napi_value     arguments[2]{};
    napi_valuetype type    = napi_undefined;
    bool           applied = false;
    if (napi_get_cb_info(env, info, &count, arguments, nullptr, nullptr) == napi_ok &&
        (count == 0 || napi_typeof(env, arguments[0], &type) == napi_ok)) {
        switch (type) {
        case napi_function: {
            bool canQuery = false;
            if (count < 2 || napi_get_value_bool(env, arguments[1], &canQuery) == napi_ok) {
                applied = SetShortcutHost(env, arguments[0], Availability::AVAILABLE, canQuery);
            }
            break;
        }
        case napi_null:
            applied = SetShortcutHost(env, nullptr, Availability::UNSUPPORTED, false);
            break;
        case napi_undefined:
            applied = SetShortcutHost(env, nullptr, Availability::UNAVAILABLE, false);
            break;
        default: break;
        }
    }
    napi_value result{};
    napi_get_boolean(env, applied, &result);
    return result;
}

/**
 * @brief Reports whether the current ability can handle pin requests.
 * @return Last availability reported by the ArkTS host.
 */
Availability Internal::QueryNativeDesktopShortcut(const Backend&) {
    std::lock_guard lock(shortcut_host.mutex_);
    return shortcut_host.availability_;
}

/**
 * @brief Reports whether the bound ArkTS host has access to launcher inventory.
 * @return Current ability or device availability for presence queries.
 */
Availability Internal::QueryNativeDesktopShortcutPresence(const Backend&) {
    std::lock_guard lock(shortcut_host.mutex_);
    if (shortcut_host.availability_ == Availability::AVAILABLE && !shortcut_host.can_query_) {
        return Availability::UNSUPPORTED;
    }
    return shortcut_host.availability_;
}

/**
 * @brief Queues a pinned shortcut inventory query on the ability thread.
 * @param name Validated name used when creating the shortcut.
 * @param completion Receives the native lookup or cancellation result.
 * @return Acceptance or an error without a callback.
 */
ActionResult Internal::RequestNativeDesktopShortcutPresence(
    std::string_view                name,
    DesktopShortcutPresenceCallback completion) {
    return QueueShortcut(
        std::make_unique<DesktopShortcutRequest>(
            DesktopShortcutRequest{std::string(name), std::move(completion)}));
}

/**
 * @brief Queues a shortcut that launches the current HarmonyOS application.
 * @param options Validated name and optional target.
 * @return Accepted request or a support or availability error.
 */
Result<DesktopShortcutResult> Internal::CreateNativeDesktopShortcut(
    const Backend&,
    const DesktopShortcutOptions& options) {
    if (!options.target_.empty()) {
        return Error{
            ErrorCode::UNSUPPORTED, "HarmonyOS launcher shortcuts require the current application"};
    }
    const auto result = QueueShortcut(
        std::make_unique<DesktopShortcutRequest>(DesktopShortcutRequest{options.name_, {}}));
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    return DesktopShortcutResult{DesktopShortcutState::REQUESTED, std::nullopt};
}

}  // namespace XOS::Platform

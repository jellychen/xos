/**
 * @file harmony-host.cc
 * @brief Routes Bluetooth commands to the ArkTS event loop without blocking it.
 */

#include "harmony-host.h"

#include "harmony-dispatch.h"
#include "../uuid.h"

#include <array>
#include <cstring>
#include <future>
#include <map>
#include <thread>

namespace XOS::Bluetooth {
namespace {

using Detail::HarmonyCommand;
using Detail::HarmonyRequest;
using Detail::NotificationQueue;

/**
 * @brief Bounds requests in the application loop and size of a framed reply.
 */
constexpr std::size_t kMaxRequests   = 64;
constexpr std::size_t kMaxPacketSize = 4 * 1024 * 1024;

/**
 * @brief Stores the live ArkTS binding, pending replies and notification routes.
 */
struct HarmonyRuntime {
    /**
     * @brief Serializes binding replacement, dispatch and callback lookup.
     */
    std::mutex mutex_;
    /**
     * @brief Environment and thread allowed to call regular Node-API methods.
     */
    napi_env        env_ = nullptr;
    std::thread::id thread_;
    /**
     * @brief Thread-safe function that schedules work on the owning event loop.
     */
    napi_threadsafe_function dispatch_ = nullptr;
    /**
     * @brief Monotonic tokens shared by sessions and requests, with zero reserved.
     */
    std::uint32_t next_id_ = 1;
    /**
     * @brief In-flight replies and connection notification sinks, keyed by token.
     */
    std::map<std::uint32_t, std::promise<Result<Bytes>>>      pending_;
    std::map<std::uint32_t, std::weak_ptr<NotificationQueue>> sessions_;
    /**
     * @brief Closed sessions awaiting cleanup on the ArkTS thread.
     */
    std::vector<std::uint32_t> retired_;
};

/**
 * @brief Supplies the process binding without running Node-API during static destruction.
 * @return Runtime registry retained for the life of the process.
 */
HarmonyRuntime& Runtime() {
    static auto* const runtime = new HarmonyRuntime;
    return *runtime;
}

/**
 * @brief Clears an exception thrown by the host dispatcher.
 * @param env Environment owning the pending exception.
 */
void ClearException(napi_env env) {
    bool pending = false;
    if (napi_is_exception_pending(env, &pending) == napi_ok && pending) {
        napi_value ignored = nullptr;
        (void)napi_get_and_clear_last_exception(env, &ignored);
    }
}

/**
 * @brief Formats an operation code as a JavaScript number.
 * @param env Environment on the ArkTS thread.
 * @param error Portable error to return to the application.
 * @return JavaScript number or null when Node-API fails.
 */
napi_value Code(napi_env env, Error error) {
    napi_value value = nullptr;
    return napi_create_uint32(env, static_cast<std::uint32_t>(error), &value) == napi_ok ? value
                                                                                         : nullptr;
}

/**
 * @brief Completes a native caller's future once, ignoring replies received after cancellation.
 * @param env Environment that owns the request dispatcher.
 * @param request Request token supplied to the application host.
 * @param result Result to deliver to the native caller.
 */
void Complete(napi_env env, std::uint32_t request, Result<Bytes>&& result) {
    auto&                 runtime = Runtime();
    const std::lock_guard lock(runtime.mutex_);
    if (runtime.env_ != env) {
        return;
    }
    const auto found = runtime.pending_.find(request);
    if (found != runtime.pending_.end()) {
        found->second.set_value(std::move(result));
        runtime.pending_.erase(found);
    }
}

/**
 * @brief Updates a live client's sink while its session token is still registered.
 * @tparam F Action accepting the notification queue.
 * @param env Environment reporting the event.
 * @param session Opaque session token.
 * @param update Short notification update serialized with session retirement.
 */
template <typename F>
void WithSink(napi_env env, std::uint32_t session, F&& update) {
    auto&                 runtime = Runtime();
    const std::lock_guard lock(runtime.mutex_);
    if (runtime.env_ != env) {
        return;
    }
    const auto found = runtime.sessions_.find(session);
    if (found != runtime.sessions_.end()) {
        if (auto sink = found->second.lock()) {
            update(*sink);
        }
    }
}

/**
 * @brief Copies a bounded JavaScript ArrayBuffer into native storage.
 * @param env Environment owning the value.
 * @param value JavaScript ArrayBuffer.
 * @return Owned bytes or an invalid argument error.
 */
Result<Bytes> ReadBuffer(napi_env env, napi_value value) {
    void*       data = nullptr;
    std::size_t size = 0;
    if (napi_get_arraybuffer_info(env, value, &data, &size) != napi_ok || size > kMaxPacketSize ||
        (size && !data)) {
        return Error::INVALID_ARGUMENT;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    return size ? Bytes(bytes, bytes + size) : Bytes{};
}

/**
 * @brief Reads a canonical GATT UUID from JavaScript.
 * @param env Environment owning the value.
 * @param value JavaScript UUID string.
 * @return Canonical UUID, or an empty string for invalid input.
 */
std::string ReadUuid(napi_env env, napi_value value) {
    std::array<char, 38> text{};
    std::size_t          size = 0;
    if (napi_get_value_string_utf8(env, value, text.data(), text.size(), &size) != napi_ok) {
        return {};
    }
    return Detail::NormalizeUuid(std::string_view(text.data(), size));
}

/**
 * @brief Marshals one request into a call to the ArkTS dispatcher.
 * @param env Owning environment on its own thread.
 * @param callback Dispatcher registered during application initialization.
 * @param request Owned inputs borrowed for this invocation.
 * @return Whether Node-API successfully called the dispatcher.
 */
bool InvokeArkTs(napi_env env, napi_value callback, const HarmonyRequest& request) {
    std::array<napi_value, 7> args{};
    napi_value                receiver = nullptr;
    void*                     buffer   = nullptr;
    const bool                valid =
        napi_get_undefined(env, &receiver) == napi_ok &&
        napi_create_uint32(env, request.id_, &args[0]) == napi_ok &&
        napi_create_uint32(env, request.session_, &args[1]) == napi_ok &&
        napi_create_uint32(env, static_cast<std::uint32_t>(request.command_), &args[2]) ==
            napi_ok &&
        napi_create_string_utf8(env, request.first_.data(), request.first_.size(), &args[3]) ==
            napi_ok &&
        napi_create_string_utf8(env, request.second_.data(), request.second_.size(), &args[4]) ==
            napi_ok &&
        napi_create_arraybuffer(env, request.value_.size(), &buffer, &args[5]) == napi_ok &&
        napi_create_uint32(env, request.option_, &args[6]) == napi_ok;
    if (valid) {
        if (!request.value_.empty()) {
            std::memcpy(buffer, request.value_.data(), request.value_.size());
        }
        if (napi_call_function(env, receiver, callback, args.size(), args.data(), nullptr) ==
            napi_ok) {
            return true;
        }
    }
    ClearException(env);
    return false;
}

/**
 * @brief Delivers retirements and a pending request to the ArkTS event loop.
 * @param env Owning environment, or null during shutdown.
 * @param callback JavaScript dispatcher registered by the application.
 * @param context Unused Node-API context.
 * @param data Owned queued request, or null for a cleanup wakeup.
 */
void CallArkTs(napi_env env, napi_value callback, void* context, void* data) noexcept {
    (void)context;
    const std::unique_ptr<HarmonyRequest> request(static_cast<HarmonyRequest*>(data));
    if (!env || !callback) {
        return;
    }
    try {
        std::vector<std::uint32_t> retired;
        bool                       active = false;
        {
            auto&                 runtime = Runtime();
            const std::lock_guard lock(runtime.mutex_);
            if (runtime.env_ != env) {
                return;
            }
            retired.swap(runtime.retired_);
            active = request && runtime.pending_.contains(request->id_) &&
                     runtime.sessions_.contains(request->session_);
        }
        for (const auto session : retired) {
            HarmonyRequest release;
            release.session_ = session;
            release.command_ = HarmonyCommand::RELEASE;
            (void)InvokeArkTs(env, callback, release);
        }
        if (active && !InvokeArkTs(env, callback, *request)) {
            Complete(env, request->id_, Error::SYSTEM_ERROR);
        }
    } catch (...) {
        if (request) {
            Complete(env, request->id_, Error::SYSTEM_ERROR);
        }
    }
}

/**
 * @brief Detaches the departing ArkTS environment and wakes its native clients.
 * @param data Environment registered as cleanup data.
 */
void CloseEnvironment(void* data) noexcept {
    auto&                 runtime = Runtime();
    const std::lock_guard lock(runtime.mutex_);
    if (runtime.env_ != static_cast<napi_env>(data)) {
        return;
    }
    auto dispatch = std::exchange(runtime.dispatch_, nullptr);
    runtime.env_  = nullptr;
    for (auto& [id, reply] : runtime.pending_) {
        reply.set_value(Error::HOST_NOT_READY);
    }
    runtime.pending_.clear();
    for (const auto& [id, weak] : runtime.sessions_) {
        if (auto sink = weak.lock()) {
            sink->End();
        }
    }
    runtime.sessions_.clear();
    runtime.retired_.clear();
    if (dispatch) {
        (void)napi_release_threadsafe_function(dispatch, napi_tsfn_abort);
    }
}

/**
 * @brief Registers the callback used to execute Bluetooth requests in ArkTS.
 * @param env The environment owning the supplied JavaScript callback.
 * @param info Callback metadata containing the dispatcher.
 * @return Numeric Bluetooth result code.
 */
napi_value Install(napi_env env, napi_callback_info info) noexcept {
    try {
        napi_value     callback = nullptr;
        std::size_t    count    = 1;
        napi_valuetype type     = napi_undefined;
        if (napi_get_cb_info(env, info, &count, &callback, nullptr, nullptr) != napi_ok ||
            count != 1 || napi_typeof(env, callback, &type) != napi_ok || type != napi_function) {
            return Code(env, Error::INVALID_ARGUMENT);
        }
        auto&                 runtime = Runtime();
        const std::lock_guard lock(runtime.mutex_);
        if (runtime.dispatch_) {
            return Code(env, Error::BUSY);
        }
        napi_value               name     = nullptr;
        napi_threadsafe_function dispatch = nullptr;
        if (napi_create_string_utf8(env, "XOS Bluetooth", NAPI_AUTO_LENGTH, &name) != napi_ok ||
            napi_create_threadsafe_function(
                env,
                callback,
                nullptr,
                name,
                kMaxRequests,
                1,
                nullptr,
                nullptr,
                nullptr,
                CallArkTs,
                &dispatch) != napi_ok) {
            return Code(env, Error::SYSTEM_ERROR);
        }
        if (napi_unref_threadsafe_function(env, dispatch) != napi_ok ||
            napi_add_env_cleanup_hook(env, CloseEnvironment, env) != napi_ok) {
            (void)napi_release_threadsafe_function(dispatch, napi_tsfn_abort);
            return Code(env, Error::SYSTEM_ERROR);
        }
        runtime.env_      = env;
        runtime.thread_   = std::this_thread::get_id();
        runtime.dispatch_ = dispatch;
        return Code(env, Error::NONE);
    } catch (...) {
        return Code(env, Error::SYSTEM_ERROR);
    }
}

/**
 * @brief Receives a completed Bluetooth host request from ArkTS.
 * @param env Environment delivering the reply.
 * @param info Reply token, error code and ArrayBuffer payload.
 * @return JavaScript undefined.
 */
napi_value Finish(napi_env env, napi_callback_info info) noexcept {
    std::uint32_t request = 0;
    try {
        std::array<napi_value, 3> args{};
        std::size_t               count = args.size();
        std::uint32_t             error = 0;
        if (napi_get_cb_info(env, info, &count, args.data(), nullptr, nullptr) != napi_ok ||
            count != args.size() || napi_get_value_uint32(env, args[0], &request) != napi_ok ||
            napi_get_value_uint32(env, args[1], &error) != napi_ok) {
            return nullptr;
        }
        if (error > static_cast<std::uint32_t>(Error::HOST_NOT_READY)) {
            Complete(env, request, Error::SYSTEM_ERROR);
        } else if (error) {
            Complete(env, request, static_cast<Error>(error));
        } else {
            Complete(env, request, ReadBuffer(env, args[2]));
        }
    } catch (...) {
        Complete(env, request, Error::SYSTEM_ERROR);
    }
    return nullptr;
}

/**
 * @brief Opens or ends a native notification stream when the ArkTS link changes.
 * @param env Environment delivering the connection state.
 * @param info Session token and connection flag.
 * @return JavaScript undefined.
 */
napi_value Link(napi_env env, napi_callback_info info) noexcept {
    try {
        std::array<napi_value, 2> args{};
        std::size_t               count     = args.size();
        std::uint32_t             session   = 0;
        bool                      connected = false;
        if (napi_get_cb_info(env, info, &count, args.data(), nullptr, nullptr) == napi_ok &&
            count == args.size() && napi_get_value_uint32(env, args[0], &session) == napi_ok &&
            napi_get_value_bool(env, args[1], &connected) == napi_ok) {
            WithSink(env, session, [&](NotificationQueue& sink) {
                if (connected) {
                    sink.Begin();
                } else {
                    sink.End();
                }
            });
        }
    } catch (...) {
        // The event loop must never receive a C++ exception.
    }
    return nullptr;
}

/**
 * @brief Copies an incoming GATT event to the native client's notification queue.
 * @param env Environment delivering the event.
 * @param info Session token, two UUIDs and the characteristic ArrayBuffer.
 * @return JavaScript undefined.
 */
napi_value Notify(napi_env env, napi_callback_info info) noexcept {
    try {
        std::array<napi_value, 4> args{};
        std::size_t               count   = args.size();
        std::uint32_t             session = 0;
        if (napi_get_cb_info(env, info, &count, args.data(), nullptr, nullptr) != napi_ok ||
            count != args.size() || napi_get_value_uint32(env, args[0], &session) != napi_ok) {
            return nullptr;
        }
        auto service        = ReadUuid(env, args[1]);
        auto characteristic = ReadUuid(env, args[2]);
        auto bytes          = ReadBuffer(env, args[3]);
        if (!service.empty() && !characteristic.empty() && bytes) {
            WithSink(env, session, [&](NotificationQueue& sink) {
                sink.Push(
                    {std::move(service), std::move(characteristic), std::move(bytes).Value()});
            });
        }
    } catch (...) {
        // An invalid or unallocatable event cannot be delivered to a native consumer.
    }
    return nullptr;
}

}  // namespace

/**
 * @brief Exposes the functions used by the app-owned ArkTS Bluetooth dispatcher.
 * @param env Node-API environment owning the native module.
 * @param exports Exports from the application's addon initializer.
 * @return Updated exports, or null if Node-API failed.
 */
napi_value ExportHarmonyBluetooth(napi_env env, napi_value exports) {
    const napi_property_descriptor methods[] = {
        {  "installBluetoothHost",
         nullptr, Install,
         nullptr, nullptr,
         nullptr, napi_default,
         nullptr                                                                                     },
        {"finishBluetoothRequest",
         nullptr,  Finish,
         nullptr, nullptr,
         nullptr, napi_default,
         nullptr                                                                                     },
        {   "reportBluetoothLink", nullptr,    Link, nullptr, nullptr, nullptr, napi_default, nullptr},
        {  "reportBluetoothValue", nullptr,  Notify, nullptr, nullptr, nullptr, napi_default, nullptr},
    };
    return napi_define_properties(env, exports, std::size(methods), methods) == napi_ok ? exports
                                                                                        : nullptr;
}

namespace Detail {

/**
 * @brief Allocates a token and registers the native client's notification sink.
 * @param notifications Shared sink that receives host GATT events.
 * @return Live session token or a host initialization error.
 */
Result<std::uint32_t> OpenHarmonySession(const std::shared_ptr<NotificationQueue>& notifications) {
    auto&                 runtime = Runtime();
    const std::lock_guard lock(runtime.mutex_);
    if (!runtime.dispatch_) {
        return Error::HOST_NOT_READY;
    }
    if (!runtime.next_id_) {
        return Error::SYSTEM_ERROR;
    }
    const auto session = runtime.next_id_++;
    runtime.sessions_.emplace(session, notifications);
    return session;
}

/**
 * @brief Unregisters a token before sending cleanup so late callbacks are discarded.
 * @param session Token that owned the host GATT session.
 */
void CloseHarmonySession(std::uint32_t session) noexcept {
    try {
        auto&                 runtime = Runtime();
        const std::lock_guard lock(runtime.mutex_);
        if (!runtime.sessions_.erase(session) || !runtime.dispatch_) {
            return;
        }
        runtime.retired_.push_back(session);
        // When the host queue is full, the next already queued callback handles this cleanup.
        (void)napi_call_threadsafe_function(runtime.dispatch_, nullptr, napi_tsfn_nonblocking);
    } catch (...) {
        // Session destruction can still proceed if the event loop cannot accept cleanup.
    }
}

/**
 * @brief Enqueues a request and waits off the ArkTS thread for a bounded reply.
 * @param request Owned operation data.
 * @param timeout Maximum wait in milliseconds.
 * @return Host reply or the dispatch failure.
 */
Result<Bytes> DispatchHarmony(HarmonyRequest&& request, std::chrono::milliseconds timeout) {
    auto&            runtime = Runtime();
    auto             work    = std::make_unique<HarmonyRequest>(std::move(request));
    std::unique_lock lock(runtime.mutex_);
    if (!runtime.dispatch_ || !runtime.sessions_.contains(work->session_)) {
        return Error::HOST_NOT_READY;
    }
    if (runtime.thread_ == std::this_thread::get_id()) {
        return Error::WRONG_THREAD;
    }
    if (!runtime.next_id_) {
        return Error::SYSTEM_ERROR;
    }
    if (runtime.pending_.size() >= kMaxRequests) {
        return Error::BUSY;
    }
    const auto requestId = runtime.next_id_++;
    work->id_            = requestId;
    auto&      promise   = runtime.pending_.try_emplace(requestId).first->second;
    auto       future    = promise.get_future();
    const auto dispatched =
        napi_call_threadsafe_function(runtime.dispatch_, work.get(), napi_tsfn_nonblocking);
    if (dispatched != napi_ok) {
        runtime.pending_.erase(requestId);
        return dispatched == napi_queue_full ? Error::BUSY : Error::HOST_NOT_READY;
    }
    (void)work.release();
    lock.unlock();
    if (future.wait_for(timeout) == std::future_status::timeout) {
        lock.lock();
        if (runtime.pending_.erase(requestId)) {
            return Error::TIMEOUT;
        }
    }
    return future.get();
}

}  // namespace Detail
}  // namespace XOS::Bluetooth

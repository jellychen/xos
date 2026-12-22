/**
 * @file clipboard.cc
 * @brief Dispatches the portable clipboard API to the system backend or host application.
 */

#include "clipboard.h"
#include "backend/native.h"
#include "host.h"
#include "mime-name.h"
#include "operation.h"

#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
#include "async-queue.h"
#endif

#include <atomic>
#include <type_traits>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Optional app-owned provider retained throughout each active call.
 */
#if defined(__cpp_lib_atomic_shared_ptr) && !defined(__EMSCRIPTEN__) && !defined(__wasi__)
std::atomic<std::shared_ptr<const Host>> currentHost;
#else
std::shared_ptr<const Host> currentHost;
#endif

/**
 * @brief Retain the current provider before using its callbacks outside the publication lock.
 * @return Current provider or null for the native backend.
 */
std::shared_ptr<const Host> GetHost() noexcept {
#if (defined(__EMSCRIPTEN__) || defined(__wasi__)) && !defined(__wasm_atomics__)
    return currentHost;
#else
    return std::atomic_load(&currentHost);
#endif
}

#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
/**
 * @brief Published native scheduler, initialized on the first asynchronous call.
 */
std::atomic<Detail::AsyncQueue*> asyncQueue{};

/**
 * @brief Obtain the process-wide native request queue.
 * @return Scheduler retained for the lifetime of the process and its native callbacks.
 */
Detail::AsyncQueue& GetAsyncQueue() {
    static auto* const queue = [] {
        auto* created = new Detail::AsyncQueue;
        asyncQueue.store(created, std::memory_order_release);
        return created;
    }();
    return *queue;
}
#endif

/**
 * @brief Read through one provider snapshot while its caller owns the clipboard reservation.
 * @param host Provider retained by the caller, or null for the native backend.
 * @param mime Optional format name.
 * @return Owned data or a clipboard error.
 */
ReadResult ReadWithHost(const Host* host, std::string_view mime) {
    return host ? host->read_(mime) : Detail::ReadNative(mime);
}

/**
 * @brief Write through one provider snapshot while its caller owns the clipboard reservation.
 * @param host Provider retained by the caller, or null for the native backend.
 * @param data Borrowed clipboard item.
 * @return Success or a clipboard error.
 */
std::error_code WriteWithHost(const Host* host, const Data& data) {
    return host ? host->write_(data) : Detail::WriteNative(data);
}

/**
 * @brief Convert a clipboard snapshot to the plain-text API's result.
 * @param result Borrowed read result from the provider.
 * @return Owned text or the provider's error.
 */
TextResult ToText(const ReadResult& result) {
    if (!result) {
        return TextResult::Failure(result.GetError());
    }
    if (const auto text = result.GetValue().GetText()) {
        return TextResult::Success(std::string(*text));
    }
    return TextResult::Success(std::nullopt);
}

/**
 * @brief Convert an error to the asynchronous operation's result type.
 * @param error Scheduling or execution error.
 * @return A result carrying the given error.
 */
template <typename Result>
Result Failure(std::error_code error) {
    if constexpr (std::is_same_v<Result, std::error_code>) {
        return error;
    } else {
        return Result::Failure(error);
    }
}

/**
 * @brief Run a provider without letting exceptions cross a native event loop.
 * @param work Clipboard operation to execute.
 * @param host Provider captured when the work was submitted.
 * @return Operation result or a translated exception.
 */
template <typename Work>
std::invoke_result_t<Work, const Host*> Run(Work& work, const Host* host) {
#if defined(__cpp_exceptions)
    using Result = std::invoke_result_t<Work, const Host*>;
    try {
        return work(host);
    } catch (const std::bad_alloc&) {
        return Failure<Result>(std::make_error_code(std::errc::not_enough_memory));
    } catch (...) {
        return Failure<Result>(std::make_error_code(std::errc::io_error));
    }
#else
    return work(host);
#endif
}

/**
 * @brief Invoke a completion without unwinding through a native event loop.
 * @param callback Application completion for this operation.
 * @param result Owned result to deliver to it.
 */
template <typename Callback, typename Result>
void Complete(const Callback& callback, Result&& result) noexcept {
#if defined(__cpp_exceptions)
    try {
        callback(std::forward<Result>(result));
    } catch (...) {
        // Application callbacks cannot unwind into GDK, GCD, or ALooper.
    }
#else
    callback(std::forward<Result>(result));
#endif
}

/**
 * @brief Own a request until its task, dispatcher error, or abandoned callback completes it.
 * @tparam Work Read or write closure with owned arguments.
 * @tparam Callback Clipboard completion signature.
 */
template <typename Work, typename Callback>
struct AsyncRequest final {
    /**
     * @brief Result produced by this request's provider.
     */
    using Result = std::invoke_result_t<Work, const Host*>;

    /**
     * @brief Capture the request before reserving the native clipboard.
     * @param work Clipboard operation with its owned arguments.
     * @param callback Application completion moved into the request.
     */
    AsyncRequest(Work&& work, Callback&& callback)
        : work_(std::move(work)), callback_(std::move(callback)) {
    }

    /**
     * @brief Release the reservation if an accepted task was destroyed without running.
     */
    ~AsyncRequest() {
        if (started_ && !claimed_.test_and_set()) {
            Finish(Failure<Result>(std::make_error_code(std::errc::operation_canceled)));
        }
    }

    /**
     * @brief Release the clipboard before delivering completion and advancing the queue.
     * @param result Completed operation or scheduling error.
     */
    void Finish(Result&& result) noexcept {
        Detail::Operation::Release();
        Complete(callback_, std::move(result));
        if (retire_) {
            retire_();
        }
    }

    /**
     * @brief Owned operation and completion, prepared before the clipboard is reserved.
     */
    Work     work_;
    Callback callback_;

    /**
     * @brief Reservation and queue callback set before handing the task to a dispatcher.
     */
    bool started_              = false;
    void (*retire_)() noexcept = nullptr;

    /**
     * @brief Set by the first task or dispatch outcome allowed to finish the request.
     */
    std::atomic_flag claimed_{};
};

/**
 * @brief Schedule a provider snapshot and report completion after its operation has finished.
 * @param work Clipboard operation and its owned input.
 * @param complete Completion receiving the value or scheduling error.
 */
template <typename Work, typename Callback>
void Submit(Work work, Callback complete) {
    using Result = std::invoke_result_t<Work, const Host*>;
    if (!complete) {
        return;
    }

    const auto host = GetHost();
    auto       state =
        std::make_shared<AsyncRequest<Work, Callback>>(std::move(work), std::move(complete));
    auto start = [host, state](void (*retire)() noexcept) noexcept {
        state->started_ = true;
        state->retire_  = retire;
        auto task       = [host, state]() noexcept {
            if (!state->claimed_.test_and_set()) {
                state->Finish(Run(state->work_, host.get()));
            }
        };
        auto dispatch = [&](const Host* provider) -> std::error_code {
            if (provider && provider->dispatch_) {
                return provider->dispatch_(std::move(task));
            }
#if defined(XOS_CLIPBOARD_NATIVE_DISPATCH)
            if (!provider) {
                return Detail::DispatchNative(std::move(task));
            }
#endif
            task();
            return {};
        };
        if (const auto error = Run(dispatch, host.get());
            error && !state->claimed_.test_and_set()) {
            state->Finish(Failure<Result>(error));
        }
    };
#if defined(__EMSCRIPTEN__) || defined(__wasi__)
    // A queued browser request can lose the user activation that permits clipboard access.
    if (!Detail::Operation::TryAcquire()) {
        Complete(
            state->callback_,
            Failure<Result>(std::make_error_code(std::errc::device_or_resource_busy)));
        return;
    }
    start(nullptr);
#else
    GetAsyncQueue().Submit([start = std::move(start)]() noexcept {
        start(+[]() noexcept { GetAsyncQueue().Finish(); });
    });
#endif
}

}  // namespace

/**
 * @brief Configure the host application that owns the OS clipboard connection.
 * @param host Shared provider, or null to use the compiled default.
 * @return Success or invalid_argument for an incomplete provider.
 */
std::error_code SetHost(std::shared_ptr<const Host> host) noexcept {
    if (host && (!host->read_ || !host->write_)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    auto install = [&](const Host*) -> std::error_code {
        auto snapshot = host ? std::make_shared<const Host>(*host) : nullptr;
#if (defined(__EMSCRIPTEN__) || defined(__wasi__)) && !defined(__wasm_atomics__)
        currentHost.swap(snapshot);
#else
        std::atomic_store(&currentHost, std::move(snapshot));
#endif
        return {};
    };
    return Run(install, nullptr);
}

/**
 * @brief Resume pending asynchronous transfers after a synchronous transfer releases its lease.
 */
void Detail::ResumeAsyncOperations() noexcept {
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
    if (auto* queue = asyncQueue.load(std::memory_order_acquire)) {
        queue->Pump();
    }
#endif
}

/**
 * @brief Report whether the process has installed a complete clipboard provider.
 * @return True when a host is configured.
 */
bool Detail::HasHost() noexcept {
    return GetHost() != nullptr;
}

/**
 * @brief Read the selected representation using the active clipboard provider.
 * @param mime Optional lowercase MIME name.
 * @return Owned data or a native access error.
 */
ReadResult Read(std::string_view mime) {
    if (!mime.empty() && !Detail::IsMimeName(mime)) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto              host = GetHost();
    const Detail::Operation operation;
    if (!operation) {
        return ReadResult::Failure(std::make_error_code(std::errc::device_or_resource_busy));
    }
    auto read = [mime](const Host* provider) { return ReadWithHost(provider, mime); };
    return Run(read, host.get());
}

/**
 * @brief Write through the active system clipboard provider.
 * @param data Borrowed owned representations.
 * @return Success or a native access error.
 */
std::error_code Write(const Data& data) {
    const auto              host = GetHost();
    const Detail::Operation operation;
    if (!operation) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    auto write = [&data](const Host* provider) { return WriteWithHost(provider, data); };
    return Run(write, host.get());
}

/**
 * @brief Read only the plain-text representation and return an owned string.
 * @return UTF-8 text, an absent value, or an access error.
 */
TextResult ReadText() {
    return ToText(Read(kText));
}

/**
 * @brief Replace the clipboard with a plain-text item.
 * @param text Borrowed NUL-free UTF-8 text.
 * @return Success or a validation or access error.
 */
std::error_code WriteText(std::string_view text) {
    Data data;
    if (const auto error = data.SetText(text)) {
        return error;
    }
    return Write(data);
}

/**
 * @brief Submit a MIME read with an owned format name.
 * @param complete Clipboard read completion.
 * @param mime Optional format name moved into the operation.
 */
void ReadAsync(ReadCallback complete, std::string mime) {
    if (!complete) {
        return;
    }
    if (!mime.empty() && !Detail::IsMimeName(mime)) {
        Complete(complete, ReadResult::Failure(std::make_error_code(std::errc::invalid_argument)));
        return;
    }
    Submit(
        [mime = std::move(mime)](const Host* host) { return ReadWithHost(host, mime); },
        std::move(complete));
}

/**
 * @brief Submit an owned item for clipboard publication.
 * @param data Item moved into the operation.
 * @param complete Clipboard write completion.
 */
void WriteAsync(Data data, WriteCallback complete) {
    Submit(
        [data = std::move(data)](const Host* host) { return WriteWithHost(host, data); },
        std::move(complete));
}

/**
 * @brief Submit a read of just the plain-text representation.
 * @param complete Plain-text read completion.
 */
void ReadTextAsync(TextCallback complete) {
    Submit([](const Host* host) { return ToText(ReadWithHost(host, kText)); }, std::move(complete));
}

/**
 * @brief Validate and copy plain text before scheduling its publication.
 * @param text Borrowed UTF-8 text.
 * @param complete Plain-text write completion.
 */
void WriteTextAsync(std::string_view text, WriteCallback complete) {
    if (!complete) {
        return;
    }
    Data data;
    if (const auto error = data.SetText(text)) {
        Complete(complete, error);
        return;
    }
    WriteAsync(std::move(data), std::move(complete));
}

}  // namespace XOS::Clipboard

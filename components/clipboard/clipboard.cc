/**
 * @file clipboard.cc
 * @brief Dispatches the portable clipboard API to the system backend or host application.
 */

#include "clipboard.h"
#include "backend/native.h"
#include "host.h"
#include "operation.h"

#include <atomic>
#include <type_traits>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Optional app-owned provider retained throughout each active call.
 */
std::shared_ptr<const Host> currentHost;

/**
 * @brief Read through one provider snapshot under the process-wide operation lease.
 * @param host Provider retained by the caller, or null for the native backend.
 * @param mime Optional format name.
 * @return Owned data or a clipboard error.
 */
ReadResult ReadWithHost(const Host* host, std::string_view mime) {
    const Detail::Operation operation;
    if (!operation) {
        return ReadResult::Failure(std::make_error_code(std::errc::device_or_resource_busy));
    }
    return host ? host->read_(mime) : Detail::ReadNative(mime);
}

/**
 * @brief Write through one provider snapshot under the process-wide operation lease.
 * @param host Provider retained by the caller, or null for the native backend.
 * @param data Borrowed clipboard item.
 * @return Success or a clipboard error.
 */
std::error_code WriteWithHost(const Host* host, const Data& data) {
    const Detail::Operation operation;
    if (!operation) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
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
void Complete(const Callback& callback, Result result) noexcept {
#if defined(__cpp_exceptions)
    try {
        callback(std::move(result));
    } catch (...) {
        // Application callbacks cannot unwind into GDK, GCD, or ALooper.
    }
#else
    callback(std::move(result));
#endif
}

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

    const auto host     = std::atomic_load(&currentHost);
    auto       callback = std::make_shared<Callback>(std::move(complete));
    auto       task     = [host, callback, work = std::move(work)]() mutable {
        Complete(*callback, Run(work, host.get()));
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
    if (const auto error = Run(dispatch, host.get())) {
        Complete(*callback, Failure<Result>(error));
    }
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
    std::atomic_store(&currentHost, std::move(host));
    return {};
}

/**
 * @brief Report whether the process has installed a complete clipboard provider.
 * @return True when a host is configured.
 */
bool Detail::HasHost() noexcept {
    return std::atomic_load(&currentHost) != nullptr;
}

/**
 * @brief Read the selected representation using the active clipboard provider.
 * @param mime Optional lowercase MIME name.
 * @return Owned data or a native access error.
 */
ReadResult Read(std::string_view mime) {
    const auto host = std::atomic_load(&currentHost);
    return ReadWithHost(host.get(), mime);
}

/**
 * @brief Write through the active system clipboard provider.
 * @param data Borrowed owned representations.
 * @return Success or a native access error.
 */
std::error_code Write(const Data& data) {
    const auto host = std::atomic_load(&currentHost);
    return WriteWithHost(host.get(), data);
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

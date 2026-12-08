/**
 * @file listener.cc
 * @brief Owns a native listener and promotes accepted streams to public channels.
 */

#include "listener.h"

#include "backend/native-listener.h"

#include <utility>

namespace XOS::Ipc {

/**
 * @brief Takes exclusive ownership of the native listener.
 * @param native Bound backend.
 */
Listener::Listener(std::unique_ptr<Detail::NativeListener> native) noexcept
    : native_(std::move(native)) {
}

/**
 * @brief Transfers the bound endpoint.
 * @param other Source listener.
 */
Listener::Listener(Listener&& other) noexcept = default;

/**
 * @brief Releases the current bound endpoint and transfers another.
 * @param other Source listener.
 * @return This listener.
 */
Listener& Listener::operator=(Listener&& other) noexcept = default;

/**
 * @brief Releases the bound endpoint.
 */
Listener::~Listener() = default;

/**
 * @brief Creates and binds a listener on the current platform.
 * @param endpoint Address to publish.
 * @return Listener or a backend error.
 */
Result<Listener> Listener::Bind(const Endpoint& endpoint) {
    auto result = Detail::BindNative(endpoint);
    if (!result) {
        return Result<Listener>::Failure(result.GetError());
    }
    return Result<Listener>::Success(Listener(std::move(result).GetValue()));
}

/**
 * @brief Accepts a stream and returns it as an independent channel.
 * @param deadline Time limit for accepting.
 * @return Channel or an error.
 */
Result<Channel> Listener::Accept(Common::Deadline deadline) {
    return AcceptWithDeadline(deadline);
}

/**
 * @brief Accepts a native stream within a cancelable budget.
 * @param deadline Time limit and optional shutdown flag.
 * @return Connected channel or an error.
 */
Result<Channel> Listener::AcceptWithDeadline(Detail::IoDeadline deadline) {
    if (!native_) {
        return Result<Channel>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    auto result = native_->Accept(deadline);
    if (!result) {
        return Result<Channel>::Failure(result.GetError());
    }
    return Result<Channel>::Success(Channel(std::move(result).GetValue()));
}

/**
 * @brief Stops listening.
 */
void Listener::Close() noexcept {
    native_.reset();
}

}  // namespace XOS::Ipc

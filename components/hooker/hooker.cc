/**
 * @file hooker.cc
 * @brief Implements the public lifecycle and the portable unsupported backend.
 */

#include "hooker.h"

#if defined(NXR_HOOKER_NATIVE)
#include "backend/session.h"
#else
namespace XOS::Hooker::Detail {

/**
 * @brief Completes the opaque type so unsupported builds need no worker implementation.
 */
class Session {};

}  // namespace XOS::Hooker::Detail
#endif

#include <new>
#include <system_error>
#include <utility>

namespace XOS::Hooker {

namespace {

/**
 * @brief Diagnostic shared by the two callback-based entry points.
 */
constexpr Error kMissingHandler{ErrorCode::INVALID_ARGUMENT, "Pass a handler to receive input."};

/**
 * @brief Validate configuration consistently before consulting platform support.
 * @param options Requested source set and capacity.
 * @return True when both options can be used to open a stream.
 */
[[nodiscard]] bool IsValid(const Options& options) noexcept {
    // Bound each queue so opening a session cannot imply an unbounded allocation.
    constexpr std::size_t kMaxCapacity = 65536;
    const Devices         devices      = options.devices_;
    return options.queue_capacity_ > 0 && options.queue_capacity_ <= kMaxCapacity &&
           (devices == Devices::KEYBOARD || devices == Devices::MOUSE ||
            devices == Devices::KEYBOARD_AND_MOUSE);
}

}  // namespace

/**
 * @brief Own the capture session for the duration of a callback loop.
 * @param handler Called on this thread with each received event.
 * @param options Input sources and queue configuration.
 * @return Success when the handler finishes, or the first startup or stream error.
 * @throws Any exception from the handler, after releasing native resources.
 */
Common::Result<void, Error> Hook::Listen(const Handler& handler, const Options& options) {
    using Result = Common::Result<void, Error>;

    if (!handler) {
        return Result::Failure(kMissingHandler);
    }

    // The owned session closes on normal return, stream failure, and stack unwinding.
    auto opened = Start(options);
    if (!opened) {
        return Result::Failure(opened.GetError());
    }
    return opened.GetValue()->Dispatch(handler);
}

/**
 * @brief Install the platform backend or return a typed diagnostic.
 * @param options Input source selection and bounded queue size.
 * @return An owned stream on success, or the installation error.
 */
Common::Result<std::unique_ptr<Hook>, Error> Hook::Start(const Options& options) {
    using Result = Common::Result<std::unique_ptr<Hook>, Error>;

    if (!IsValid(options)) {
        return Result::Failure(Error{
            ErrorCode::INVALID_ARGUMENT,
            "Choose valid devices and a queue capacity from 1 to 65536."});
    }

#if defined(NXR_HOOKER_X11)
    /*
     * Reject an incompatible session before allocating the event queue or launching a worker.
     */
    if (IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED) {
        return Result::Failure(Error{
            ErrorCode::UNSUPPORTED,
            "The Wayland session does not expose a desktop-wide passive input hook."});
    }
#endif

#if defined(NXR_HOOKER_NATIVE)
    try {
        auto hook = std::unique_ptr<Hook>(new Hook(std::make_unique<Detail::Session>(options)));
        if (const auto error = hook->session_->Start()) {
            return Result::Failure(*error);
        }
        return Result::Success(std::move(hook));
    } catch (const std::bad_alloc&) {
        return Result::Failure(
            Error{ErrorCode::RESOURCE_EXHAUSTED, "Could not allocate input hook storage."});
    } catch (const std::system_error& error) {
        const auto code = error.code() == std::errc::resource_unavailable_try_again
                              ? ErrorCode::RESOURCE_EXHAUSTED
                              : ErrorCode::SYSTEM_ERROR;
        return Result::Failure(Error{
            code,
            "Could not start the input hook worker.",
            static_cast<std::uint32_t>(error.code().value())});
    }
#elif defined(NXR_HOOKER_X11_DEPENDENCIES_MISSING)
    return Result::Failure(Error{
        ErrorCode::UNSUPPORTED,
        "Build with the xcb and xcb-record development packages to enable the X11 input hook."});
#else
    return Result::Failure(Error{
        ErrorCode::UNSUPPORTED,
        "Global input observation is unavailable on this platform or was disabled at build time."});
#endif
}

/**
 * @brief Transfer the session into the public owner.
 * @param session Native session with preallocated event storage.
 */
Hook::Hook(std::unique_ptr<Detail::Session> session) noexcept : session_(std::move(session)) {
}

/**
 * @brief Destroy the session, joining any active native worker.
 */
Hook::~Hook() = default;

/**
 * @brief Forward a read request to the session's bounded event stream.
 * @param timeout Maximum wait for an event or stream state change.
 * @return An event, a timeout, or the stream error.
 */
Common::Result<std::optional<Event>, Error> Hook::Next(std::chrono::milliseconds timeout) {
#if defined(NXR_HOOKER_NATIVE)
    return session_->Next(timeout);
#else
    static_cast<void>(timeout);
    return Common::Result<std::optional<Event>, Error>::Failure(
        Error{ErrorCode::UNSUPPORTED, "Global input observation is unavailable in this build."});
#endif
}

/**
 * @brief Read until the handler, the owning application, or the backend ends dispatch.
 * @param handler Application code called on the consuming thread.
 * @return Success on a requested exit, or the first input error.
 * @throws Any exception from the handler.
 */
Common::Result<void, Error> Hook::Dispatch(const Handler& handler) {
    using Result = Common::Result<void, Error>;

    if (!handler) {
        return Result::Failure(kMissingHandler);
    }

    // Reuse the blocking read so callback and polling consumers see the same stream semantics.
    for (;;) {
        const auto next = Next();
        if (!next) {
            if (next.GetError().code_ == ErrorCode::STOPPED) {
                return Result::Success();
            }
            return Result::Failure(next.GetError());
        }

        if (const auto& event = next.GetValue(); event && !handler(*event)) {
            return Result::Success();
        }
    }
}

/**
 * @brief Stop the native worker and settle any pending reads.
 */
void Hook::Stop() noexcept {
#if defined(NXR_HOOKER_NATIVE)
    session_->Stop();
#endif
}

}  // namespace XOS::Hooker

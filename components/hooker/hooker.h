/**
 * @file hooker.h
 * @brief Owns an asynchronous, observation-only desktop input hook.
 */

#ifndef NXR_HOOKER_HOOKER_H
#define NXR_HOOKER_HOOKER_H

#include "error.h"
#include "event.h"
#include "options.h"
#include "system-support.h"

#include "common/types/result.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>

namespace XOS::Hooker {

namespace Detail {
class Session;
}

/**
 * @brief Owns a capture session created by Start() and releases it upon destruction.
 * @details Read on a consumer thread, or poll with Next(0ms) from an existing event loop.
 *          Next() and Stop() may run concurrently while callers keep the owner alive.
 */
class Hook final {
public:

    /**
     * @brief Receives a borrowed event and returns true to continue or false to finish.
     */
    using Handler = std::function<bool(const Event&)>;

    /**
     * @brief Open and consume a hook in one call, releasing native resources before returning.
     * @param handler Runs on the calling thread. Return false to finish successfully.
     * @param options Input sources and capacity copied into the session.
     * @return Success on a requested exit, or the first startup or stream error.
     * @throws Any exception from the handler, after closing the hook.
     * @details This call blocks. Keep GUI event loops responsive by calling it on a worker.
     */
    [[nodiscard]] static Common::Result<void, Error> Listen(
        const Handler& handler,
        const Options& options = {});

    /**
     * @brief Install the selected native input listeners and start buffering events.
     * @param options Input sources and capacity copied into the session.
     * @return An owned running hook, or an actionable startup error.
     */
    [[nodiscard]] static Common::Result<std::unique_ptr<Hook>, Error> Start(
        const Options& options = {});

    /**
     * @brief Stop capture and join the worker before releasing its state.
     */
    ~Hook();

    /**
     * @brief Read the oldest buffered event or wait for input.
     * @param timeout Wait limit. Zero or negative polls immediately. The default waits
     * indefinitely.
     * @return An event, an empty optional on timeout, or a recoverable or terminal stream error.
     * @details After QUEUE_OVERFLOW, reset any derived input state and resume reading. Other
     *          errors end the stream. Concurrent readers compete for the same queue.
     */
    [[nodiscard]] Common::Result<std::optional<Event>, Error> Next(
        std::chrono::milliseconds timeout = (std::chrono::milliseconds::max)());

    /**
     * @brief Deliver input on the calling thread until the handler returns false or Stop() is
     * called.
     * @param handler Invoked without library locks held. Return false to finish dispatching.
     * @return Success on a requested exit, or the first stream error.
     * @throws Any exception from the handler.
     * @details The hook remains owned by the caller. After overflow, reset derived input state
     *          and call Dispatch() or Next() again.
     */
    [[nodiscard]] Common::Result<void, Error> Dispatch(const Handler& handler);

    /**
     * @brief Stop capture, discard buffered events, and wake every waiting reader.
     * @details Repeated and concurrent calls return after the same worker has been joined.
     */
    void Stop() noexcept;

private:

    /**
     * @brief Adopt a new session before starting the worker.
     * @param session Owned capture session.
     */
    explicit Hook(std::unique_ptr<Detail::Session> session) noexcept;

    /**
     * @brief Keep ownership of the native session unique.
     */
    Hook(const Hook&)            = delete;
    Hook& operator=(const Hook&) = delete;

    /**
     * @brief Owns the worker and the shared state used by readers.
     */
    std::unique_ptr<Detail::Session> session_;
};

}  // namespace XOS::Hooker

#endif  // NXR_HOOKER_HOOKER_H

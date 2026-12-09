/**
 * @file client.h
 * @brief Exposes the asynchronous Comet push client.
 */

#ifndef XOS_COMET_CLIENT_CLIENT_H
#define XOS_COMET_CLIENT_CLIENT_H

#include "client-options.h"
#include "../event.h"
#include "../state.h"

#include <memory>

namespace XOS::Comet {

namespace Detail {
class Engine;
}

/**
 * @brief Owns one independently configured client and its I/O worker.
 * @details Public operations can overlap while this object is alive. Callbacks run serially
 *          on the I/O worker and may call public operations. Coordinate destruction with
 *          concurrent callers. Create a new instance after a successful Start and final stop.
 */
class Client final {
public:

    /**
     * @brief Copy options and retain the observer.
     * @param options Endpoint, credentials and timeouts.
     * @param events Optional observer of client events.
     * @throws std::invalid_argument If options are invalid.
     */
    explicit Client(const ClientOptions& options, const EventHandler& events = {});

    /**
     * @brief Request shutdown and join the I/O thread when called off that thread.
     */
    ~Client();

    Client(const Client&)            = delete;
    Client& operator=(const Client&) = delete;

    /**
     * @brief Start asynchronously and report connection results through events.
     * @return Error if the worker could not start or this instance already started.
     */
    [[nodiscard]] std::error_code Start();

    /**
     * @brief Stop the worker and cancel further retries without waiting for callbacks.
     */
    void Stop() noexcept;

    /**
     * @brief Read the endpoint's lifecycle state from any thread.
     * @return Atomic state snapshot.
     */
    [[nodiscard]] State GetState() const noexcept;

    /**
     * @brief Request one HELLO round-trip measurement on the authenticated connection.
     * @return Immediate status. The HELLO event reports the result asynchronously.
     */
    [[nodiscard]] std::error_code SendHello();

private:

    /**
     * @brief Shared worker state retained during asynchronous teardown.
     */
    std::shared_ptr<Detail::Engine> engine_;
};

}  // namespace XOS::Comet

#endif

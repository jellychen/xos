/**
 * @file state.h
 * @brief Defines the observable lifecycle of an asynchronous Comet endpoint.
 */

#ifndef XOS_COMET_STATE_H
#define XOS_COMET_STATE_H

namespace XOS::Comet {

/**
 * @brief One published endpoint state. Peer transitions are reported separately as events.
 */
enum class State {
    /**
     * @brief No worker has started.
     */
    IDLE,
    /**
     * @brief The worker is opening the selected transport.
     */
    STARTING,
    /**
     * @brief The server is accepting connections.
     */
    LISTENING,
    /**
     * @brief The client is resolving or opening a remote endpoint.
     */
    CONNECTING,
    /**
     * @brief The client is verifying and measuring multiple remote endpoints.
     */
    SELECTING,
    /**
     * @brief The client is awaiting authentication or candidate activation.
     */
    AUTHENTICATING,
    /**
     * @brief The client has an authenticated active connection.
     */
    ONLINE,
    /**
     * @brief The active connection was removed.
     */
    DISCONNECTED,
    /**
     * @brief A fresh connection round is scheduled.
     */
    RETRY_WAIT,
    /**
     * @brief No further producer work is accepted, and transport shutdown is in progress.
     */
    STOPPING,
    /**
     * @brief All native operations and final callbacks have been drained.
     */
    STOPPED,
};

}  // namespace XOS::Comet

#endif

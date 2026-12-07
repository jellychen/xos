/**
 * @file wakeup.h
 * @brief Declares a pollable cross-thread wakeup for QUIC event waits.
 */

#ifndef XOS_NET_P2P_WAKEUP_H
#define XOS_NET_P2P_WAKEUP_H

namespace XOS::NetP2p::Detail {

/**
 * @brief Owns a nonblocking pipe or socket used to interrupt a wait.
 * @details The event-loop thread owns and drains the descriptor. Stop callbacks
 * can signal it from another thread while the object remains alive.
 */
class Wakeup {
public:

    /**
     * @brief Allocates and configures the wakeup descriptors.
     * @param family Address family to use on Windows.
     * @throws std::system_error If descriptor setup fails.
     * @throws std::runtime_error If Windows datagram setup fails.
     */
    explicit Wakeup(int family);

    Wakeup(const Wakeup&)            = delete;
    Wakeup& operator=(const Wakeup&) = delete;

    /**
     * @brief Releases the descriptors after stop callbacks have been removed.
     */
    ~Wakeup();

    /**
     * @brief Gets the descriptor to monitor for readability.
     * @return The read descriptor of the pipe or socket.
     */
    [[nodiscard]] int Descriptor() const noexcept;

    /**
     * @brief Makes the receive descriptor readable from a stop callback.
     */
    void Signal() const noexcept;

    /**
     * @brief Discards notifications left by a previous wait.
     */
    void Drain() const noexcept;

private:

    /**
     * @brief Pollable read descriptor, or the socket on Windows.
     */
    int reader_ = -1;

    /**
     * @brief Pipe write descriptor on POSIX, or the same socket on Windows.
     */
    int writer_ = -1;
};

}  // namespace XOS::NetP2p::Detail

#endif

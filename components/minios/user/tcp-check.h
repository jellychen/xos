/**
 * @file tcp-check.h
 * @brief Guest-side exercises for the POSIX TCP runtime.
 */

#ifndef MINIOS_USER_TCP_CHECK_H
#define MINIOS_USER_TCP_CHECK_H

namespace XOS::MiniOS::User {

/**
 * @brief Exercises blocking TCP sockets on loopback, including half-close and refusal.
 * @return True when the bidirectional exchange and refusal returned expected results.
 */
[[nodiscard]] bool CheckLoopbackTcp() noexcept;

/**
 * @brief Listens on the QEMU forwarded address and echoes a connection.
 * @return Zero for success or a nonzero diagnostic exit value.
 */
[[nodiscard]] int RunTcpEcho() noexcept;

/**
 * @brief Connects to the QEMU host alias and exchanges a short stream.
 * @param port Decimal service port.
 * @return Zero on success or a diagnostic exit value.
 */
[[nodiscard]] int RunTcpConnect(const char* port) noexcept;

}  // namespace XOS::MiniOS::User

#endif

/**
 * @file channel.h
 * @brief Bounded, ordered frames over the app group's Unix domain socket.
 */

#ifndef STRATA_PLATFORM_MACOS_NATIVE_CHANNEL_H
#define STRATA_PLATFORM_MACOS_NATIVE_CHANNEL_H

#include "message.h"
#include <string_view>

namespace XOS::Strata::Platform::Native {

/**
 * @brief Check the local peer and bound stalled transfers.
 * @param fd Connected socket owned by the caller.
 * @return Zero or a positive errno.
 */
[[nodiscard]] int Configure(int fd) noexcept;

/**
 * @brief Send one header and optional bytes without copying the payload.
 * @param fd Connected local socket.
 * @param message Header copied before setting the payload size.
 * @param bytes Borrowed data for this call.
 * @return Zero or a positive errno.
 */
[[nodiscard]] int Send(int fd, const Message& message, std::string_view bytes) noexcept;

/**
 * @brief Receive and validate a header before allocating any storage.
 * @param fd Connected local socket.
 * @param message Receives the fixed header.
 * @return Zero or a positive errno.
 */
[[nodiscard]] int Header(int fd, Message& message) noexcept;

/**
 * @brief Fetch exactly the advertised bytes, retrying interrupted reads.
 * @param fd Connected local socket.
 * @param data Writable storage, null only for an empty payload.
 * @param size Validated payload length.
 * @return Zero or a positive errno.
 */
[[nodiscard]] int Receive(int fd, void* data, std::size_t size) noexcept;

}

#endif

/**
 * @file socket-options.h
 * @brief Native socket option access shared by local and Internet transports.
 */

#ifndef MINIOS_NET_SOCKET_OPTIONS_H
#define MINIOS_NET_SOCKET_OPTIONS_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

class AddressSpace;
struct SocketDescription;

/**
 * @brief Writes a possibly truncated integer socket option.
 * @param space Calling address space.
 * @param value Kernel option value.
 * @param output User option data pointer.
 * @param length User pointer to byte capacity on input and copied byte count on output.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int
WriteSocketOption(AddressSpace& space, int value, uintptr_t output, uintptr_t length) noexcept;

/**
 * @brief Validates a complete interval before publishing changes to all aliases.
 * @param space Owner of the option buffers.
 * @param socket Description shared by all aliases.
 * @param args Borrowed socket option arguments including user addresses.
 * @param setting True for an update, false for a capacity-limited query.
 * @return Zero on success or a negative error without changing the interval.
 */
[[nodiscard]] int TimeoutOption(
    AddressSpace&      space,
    SocketDescription& socket,
    const uint64_t*    args,
    bool               setting) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif

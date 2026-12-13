/**
 * @file socket-address.h
 * @brief Checked sockaddr_in access shared by the POSIX transports.
 */

#ifndef MINIOS_NET_SOCKET_ADDRESS_H
#define MINIOS_NET_SOCKET_ADDRESS_H

#include "arch/arm64/mmu.h"
#include "net/endpoint.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Encode a validated and capacity-limited sockaddr prefix.
 */
[[nodiscard]] bool WriteEndpointBytes(
    AddressSpace& space,
    Endpoint      endpoint,
    uintptr_t     name,
    unsigned      copied) noexcept;

/**
 * @brief Reads a host-order endpoint from caller-owned sockaddr_in data.
 * @param space Calling address space.
 * @param pointer User pointer to the sockaddr.
 * @param length Caller-provided address size.
 * @param endpoint Output endpoint.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ReadEndpoint(
    const AddressSpace& space,
    uintptr_t           pointer,
    size_t              length,
    Endpoint&           endpoint,
    bool                ipv6    = false,
    bool                binding = false) noexcept;

/**
 * @brief Writes an optional peer address and its actual socklen_t.
 * @param space Calling address space.
 * @param endpoint Host-order address to encode.
 * @param name User address pointer, or zero when the caller ignores the peer.
 * @param size User pointer to the supplied capacity and returned address size.
 * @return True when both requested writes are valid.
 */
[[nodiscard]] bool
WriteEndpoint(AddressSpace& space, Endpoint endpoint, uintptr_t name, uintptr_t size) noexcept;

/**
 * @brief Copies a socket address with mandatory address and length arguments.
 * @param space Calling address space.
 * @param endpoint Host-order address to return.
 * @param name Destination sockaddr pointer.
 * @param size User pointer to the supplied capacity and returned length.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int
ReadSocketName(AddressSpace& space, Endpoint endpoint, uintptr_t name, uintptr_t size) noexcept;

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

}  // namespace XOS::MiniOS::Detail

#endif

/**
 * @file socket-address.cc
 * @brief Shared user sockaddr validation for IPv4 transports.
 */

#include "net/socket-address.h"

#include "abi/syscall.h"
#include "net/wire.h"
#include "net/ipv6.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;
constexpr unsigned kSockaddrLength = 16;

}  // namespace

/**
 * @brief Reads sockaddr_in from checked user memory.
 * @param space Calling process address space.
 * @param pointer User address of the sockaddr.
 * @param length Caller-provided sockaddr byte length.
 * @param endpoint Decoded endpoint output.
 * @return Zero or negated error.
 */
int ReadEndpoint(
    const AddressSpace& space,
    uintptr_t           pointer,
    size_t              length,
    Endpoint&           endpoint,
    bool                ipv6,
    bool                binding) noexcept {
    if (ipv6) {
        uint8_t bytes[28];
        if (length < sizeof(bytes)) {
            return -kInvalid;
        }
        if (!space.Read(bytes, pointer, sizeof(bytes))) {
            return -kFault;
        }
        if (bytes[0] != kInet6 || bytes[1]) {
            return -kUnsupported;
        }

        const auto address = ReadBe32(bytes + 20);
        if (!Ipv6AddressMatches(bytes + 8, address) || (binding && address > kIpv6Host)) {
            return binding ? -kAddressUnavailable : -kNetworkUnreachable;
        }
        endpoint = {binding || address ? address : 1, ReadBe16(bytes + 2), true};
        return 0;
    }
    uint8_t bytes[kSockaddrLength];
    if (length < sizeof(bytes)) {
        return -kInvalid;
    }
    if (!space.Read(bytes, pointer, sizeof(bytes))) {
        return -kFault;
    }
    if (bytes[0] != kInet || bytes[1] != 0) {
        return -kUnsupported;
    }
    endpoint = {ReadBe32(bytes + 4), ReadBe16(bytes + 2)};
    return 0;
}

/**
 * @brief Copies an IPv4 source address, respecting the caller's sockaddr capacity.
 * @param space Userspace destination owner.
 * @param endpoint Origin of the pending packet.
 * @param name User sockaddr pointer, or zero to ignore the source address.
 * @param size User pointer to the supplied and actual lengths.
 * @return True when both requested writes are valid.
 */
bool WriteEndpoint(
    AddressSpace& space,
    Endpoint      endpoint,
    uintptr_t     name,
    uintptr_t     size) noexcept {
    if (name == 0) {
        return true;
    }
    uint32_t capacity;
    if (!space.Read(&capacity, size, sizeof(capacity))) {
        return false;
    }

    const uint32_t actual = endpoint.ipv6_ ? 28 : kSockaddrLength;
    const uint32_t copied = capacity < actual ? capacity : actual;
    if (!space.PrepareWrite(name, copied) || !space.PrepareWrite(size, sizeof(actual))) {
        return false;
    }

    return WriteEndpointBytes(space, endpoint, name, copied) &&
           space.WriteDirect(size, &actual, sizeof(actual));
}

bool WriteEndpointBytes(
    AddressSpace& space,
    Endpoint      endpoint,
    uintptr_t     name,
    unsigned      copied) noexcept {
    uint8_t bytes[28]{};
    bytes[0] = endpoint.ipv6_ ? kInet6 : kInet;
    WriteBe16(bytes + 2, endpoint.port_);
    if (endpoint.ipv6_) {
        WriteIpv6Address(bytes + 8, endpoint.address_);
    } else {
        WriteBe32(bytes + 4, endpoint.address_);
    }
    return copied <= sizeof(bytes) && space.WriteDirect(name, bytes, copied);
}

/**
 * @brief Returns the requested socket address and its actual sockaddr size.
 * @param space Calling address space.
 * @param endpoint Socket address in host order.
 * @param name Destination sockaddr pointer.
 * @param size Input and output length pointer.
 * @return Zero or EFAULT.
 */
int ReadSocketName(
    AddressSpace& space,
    Endpoint      endpoint,
    uintptr_t     name,
    uintptr_t     size) noexcept {
    return name != 0 && WriteEndpoint(space, endpoint, name, size) ? 0 : -kFault;
}

/**
 * @brief Validates both output buffers before writing a socket option and its length.
 * @param space Calling address space.
 * @param value Integer option value.
 * @param output Option data pointer.
 * @param length Input and output size pointer.
 * @return Zero or EFAULT.
 */
int WriteSocketOption(AddressSpace& space, int value, uintptr_t output, uintptr_t length) noexcept {
    uint32_t capacity;
    if (!space.Read(&capacity, length, sizeof(capacity))) {
        return -kFault;
    }

    const uint32_t copied = capacity < sizeof(value) ? capacity : sizeof(value);
    if (!space.PrepareWrite(output, copied) || !space.PrepareWrite(length, sizeof(copied))) {
        return -kFault;
    }
    static_cast<void>(space.WriteDirect(output, &value, copied));
    static_cast<void>(space.WriteDirect(length, &copied, sizeof(copied)));
    return 0;
}

}  // namespace XOS::MiniOS::Detail

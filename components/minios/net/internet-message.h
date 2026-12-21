/**
 * @file internet-message.h
 * @brief Stable user message snapshots for datagrams and connected byte streams.
 */

#ifndef MINIOS_NET_INTERNET_MESSAGE_H
#define MINIOS_NET_INTERNET_MESSAGE_H

#include "abi/syscall.h"
#include "net/socket-address.h"
#include "process/io-vector.h"
#include "user/include/sys/message.h"

namespace XOS::MiniOS::Detail {

struct InternetMessage {
    /**
     * @brief Validated copy of the user message header.
     */
    msghdr header_{};

    /**
     * @brief Payload ranges borrowed for this operation.
     */
    IoVectors vectors_;

    /**
     * @brief Total payload size in bytes across all vectors.
     */
    size_t length_ = 0;

    /**
     * @brief Peer address associated with the current message.
     */
    uintptr_t address_ = 0;

    /**
     * @brief Import all ranges before any operation can consume data or send a packet.
     */
    int Import(AddressSpace& space, uintptr_t address, bool reading) noexcept {
        address_ = address;
        if (!space.Read(&header_, address, sizeof(header_))) {
            return -Abi::kFault;
        }
        if (static_cast<unsigned>(header_.msg_iovlen) > IoVectors::kLimit) {
            return -Abi::kMessageSize;
        }
        if (!reading && header_.msg_controllen) {
            return -Abi::kUnsupported;
        }
        if (reading && !space.PrepareWrite(address, sizeof(header_))) {
            return -Abi::kFault;
        }
        if (header_.msg_iovlen) {
            if (int error = vectors_.Import(
                    space, reinterpret_cast<uintptr_t>(header_.msg_iov), header_.msg_iovlen)) {
                return error;
            }
        }
        for (int i = 0; i < header_.msg_iovlen; ++i) {
            if (vectors_[i].size_ > INT64_MAX - length_) {
                return -Abi::kInvalid;
            }
            length_ += vectors_[i].size_;
        }
        return 0;
    }

    /**
     * @brief Copy a prefix into transport storage. Empty spans never dereference their base.
     */
    bool Gather(const AddressSpace& space, uint8_t* bytes, size_t count) const noexcept {
        for (int i = 0; i < header_.msg_iovlen && count; ++i) {
            const auto&  span = vectors_[i];
            const size_t part = span.size_ < count ? span.size_ : count;
            if (part && !space.Read(bytes, span.address_, part)) {
                return false;
            }
            bytes += part;
            count -= part;
        }
        return count == 0;
    }

    /**
     * @brief Complete all user writes before removing bytes from the socket.
     */
    bool Deliver(
        AddressSpace&   space,
        const uint8_t*  data,
        size_t          size,
        const Endpoint* peer,
        int             flags = 0) noexcept {
        const auto     name   = reinterpret_cast<uintptr_t>(header_.msg_name);
        const unsigned actual = peer && name ? (peer->ipv6_ ? 28 : 16) : 0;
        const unsigned copied = actual < header_.msg_namelen ? actual : header_.msg_namelen;
        if (copied && !space.PrepareWrite(name, copied)) {
            return false;
        }
        if (!ScatterInput(space, vectors_, header_.msg_iovlen, data, size)) {
            return false;
        }
        if (copied && !WriteEndpointBytes(space, *peer, name, copied)) {
            return false;
        }

        header_.msg_namelen    = actual;
        header_.msg_controllen = 0;
        header_.msg_flags      = flags;
        return space.WriteDirect(address_, &header_, sizeof(header_));
    }
};
}  // namespace XOS::MiniOS::Detail

#endif

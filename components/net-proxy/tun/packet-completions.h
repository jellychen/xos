/**
 * @file packet-completions.h
 * @brief Reports completed operations from the asynchronous packet event loop.
 */

#ifndef XOS_NET_PROXY_PACKET_COMPLETIONS_H
#define XOS_NET_PROXY_PACKET_COMPLETIONS_H

#include "../result.h"
#include "packet-write-result.h"

#include <optional>

namespace XOS::NetProxy {

/**
 * @brief Completions returned by one dispatch of a packet channel.
 */
struct PacketCompletions {
    /**
     * @brief Processed receive slots or the receive error, when a read completed.
     */
    std::optional<Result<std::size_t>> read_;

    /**
     * @brief Confirmed send prefix and its error, when a write completed.
     */
    std::optional<PacketWriteResult> write_;
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_PACKET_COMPLETIONS_H

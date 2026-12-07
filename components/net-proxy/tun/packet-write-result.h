/**
 * @file packet-write-result.h
 * @brief Reports how much of a packet batch was delivered.
 */

#ifndef XOS_NET_PROXY_PACKET_WRITE_RESULT_H
#define XOS_NET_PROXY_PACKET_WRITE_RESULT_H

#include <cstddef>
#include <system_error>

namespace XOS::NetProxy {

/**
 * @brief Describes the successfully written prefix of a batch and any known error.
 */
struct PacketWriteResult {
    /**
     * @brief Number of consecutive packets confirmed written, starting from the first packet.
     */
    std::size_t packets_written_ = 0;

    /**
     * @brief First reported error. A short write can also occur without an error.
     */
    std::error_code error_{};
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_PACKET_WRITE_RESULT_H

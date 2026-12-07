/**
 * @file progress.h
 * @brief Reports nonblocking operation progress.
 */

#ifndef XOS_NET_P2P_PROGRESS_H
#define XOS_NET_P2P_PROGRESS_H

namespace XOS::NetP2p {

/**
 * @brief Describes the result of a nonblocking operation.
 */
enum class Progress {
    /**
     * @brief The operation completed or transferred bytes.
     */
    READY,
    /**
     * @brief Drive endpoint events and retry the operation.
     */
    PENDING,
    /**
     * @brief The peer sent an orderly end-of-stream marker.
     */
    END_OF_STREAM,
};

}  // namespace XOS::NetP2p

#endif

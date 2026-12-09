/**
 * @file push-request.h
 * @brief Holds an admitted send until the server worker processes it.
 */

#ifndef XOS_COMET_PUSH_REQUEST_H
#define XOS_COMET_PUSH_REQUEST_H

#include "peer-state.h"

namespace XOS::Comet::Detail {

/**
 * @brief One targeted or broadcast send and its completion state.
 */
struct PushRequest {
    /**
     * @brief Empty for a broadcast, or an exact session ID.
     */
    std::string session_;
    /**
     * @brief Shared wire bytes, logical queue charge and completion callback.
     */
    Frame       frame_;
    std::size_t charge_ = 0;
    PushHandler completion_;
    /**
     * @brief Snapshot size, accumulated results and safe cursor for incremental broadcast.
     */
    PushResult    result_;
    PeerState*    cursor_ = nullptr;
    std::uint64_t cutoff_ = 0;
};

}  // namespace XOS::Comet::Detail

#endif

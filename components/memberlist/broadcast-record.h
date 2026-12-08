/**
 * @file broadcast-record.h
 * @brief Tracks retransmissions of one advertisement or application broadcast.
 */

#ifndef XOS_MEMBERLIST_BROADCAST_RECORD_H
#define XOS_MEMBERLIST_BROADCAST_RECORD_H

#include "completion.h"

#include <memory>
#include <string>

namespace XOS::Memberlist::Detail {

/**
 * @brief Tracks retransmissions of one advertisement or application broadcast.
 */
struct BroadcastRecord {
    /**
     * @brief Name replaced by a newer advertisement, or empty for application messages.
     */
    std::string name_;

    /**
     * @brief Serialized outgoing command before framing.
     */
    Bytes bytes_;

    /**
     * @brief Optional notification to resolve after sufficient transmissions.
     */
    std::shared_ptr<Completion> completion_;

    /**
     * @brief Successful transmission count for queue ordering and expiry.
     */
    unsigned sent_ = 0;
};

}

#endif

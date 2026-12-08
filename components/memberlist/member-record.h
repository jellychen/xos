/**
 * @file member-record.h
 * @brief Stores timers and confirmation witnesses for a membership entry.
 */

#ifndef XOS_MEMBERLIST_MEMBER_RECORD_H
#define XOS_MEMBERLIST_MEMBER_RECORD_H

#include "backend-types.h"
#include "node.h"

#include <set>

namespace XOS::Memberlist::Detail {

/**
 * @brief Stores timers and confirmation witnesses for a membership entry.
 */
struct MemberRecord {
    /**
     * @brief Latest member advertisement.
     */
    Node node_;

    /**
     * @brief Time of latest state transition and expiry of a suspicion.
     */
    Clock::time_point changed_;
    Clock::time_point deadline_;

    /**
     * @brief Distinct witnesses supporting the current suspicion.
     */
    std::set<std::string> confirmations_;

    /**
     * @brief Number of extra witnesses that can shorten the suspicion timeout.
     */
    unsigned required_ = 0;
};

}

#endif

/**
 * @file query-choice.h
 * @brief Retain spatial query alternatives while recording guarded walks.
 */

#ifndef PARALLIX_CORE_NODES_QUERY_CHOICE_H
#define PARALLIX_CORE_NODES_QUERY_CHOICE_H

#include "bvh-query.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Keep both predicates on the host and select one per device lane.
 */
struct QueryChoice {
    /**
     * @brief Recorded boolean snapshot shared by both branch guards.
     */
    Value condition_;

    /**
     * @brief Predicate and binding used on true lanes.
     */
    BvhQuery yes_;

    /**
     * @brief Predicate and binding used on false lanes.
     */
    BvhQuery no_;
};

}  // namespace XOS::Parallix::Detail

#endif

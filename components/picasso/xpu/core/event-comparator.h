/**
 * @file event-comparator.h
 * @brief Coverage collapse event comparator.
 */

/*
 * Copyright 2020 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_EVENT_COMPARATOR_H
#define XOS_PICASSO_XPU_CORE_EVENT_COMPARATOR_H

#include "event.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Heap ordering for inward or outward collapse events.
 */
struct FeatherTriangulator::EventComparator {
    /**
     * @brief Priority comparison for queued collapses.
     */
    enum class Op {
        /**
         * @brief Prioritize larger coverage values.
         */
        LESS_THAN,

        /**
         * @brief Prioritize smaller coverage values.
         */
        GREATER_THAN
    };

    /**
     * @brief Initialize heap ordering for inward or outward collapse events.
     * @param op Priority comparison for coverage events.
     */
    EventComparator(Op op) : op_(op) {
    }

    /**
     * @brief Compare queued events by collapse coverage.
     * @param e1 First queued event.
     * @param e2 Second queued event.
     * @return True when the first event has lower priority.
     */
    bool operator()(Event* const& e1, Event* const& e2) {
        return op_ == Op::LESS_THAN ? e1->alpha_ < e2->alpha_ : e1->alpha_ > e2->alpha_;
    }

    /**
     * @brief Heap ordering selected for this offset direction.
     */
    Op op_;
};

}

#endif

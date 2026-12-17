/**
 * @file insert-loop-result.h
 * @brief Insert loop result used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_INSERT_LOOP_RESULT_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_INSERT_LOOP_RESULT_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Insert loop result for chamfer editing.
 */
struct InsertLoopResult {
    /**
     * @brief New loop in storage order.
     */
    std::vector<Vertex> new_loop_;

    /**
     * @brief New order in storage order.
     */
    std::vector<InsetOrderEntry> new_order_;
};
}

#endif

/**
 * @file pair-key.h
 * @brief Pair key used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_PAIR_KEY_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_PAIR_KEY_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Pair key for chamfer editing.
 */
struct PairKey {
    /**
     * @brief First component.
     */
    IndexType a_{};

    /**
     * @brief Second component.
     */
    IndexType b_{};

    /**
     * @brief Tests the two values for equality.
     * @param rhs Right operand of the comparison or arithmetic operation.
     * @return True if the compared values are equal.
     */
    bool operator==(const PairKey& rhs) const {
        return a_ == rhs.a_ && b_ == rhs.b_;
    }
};
}

#endif

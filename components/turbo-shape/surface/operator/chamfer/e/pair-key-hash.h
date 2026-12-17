/**
 * @file pair-key-hash.h
 * @brief Pair key hash used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_PAIR_KEY_HASH_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_PAIR_KEY_HASH_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"
#include "pair-key.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Pair key hash for chamfer editing.
 */
struct PairKeyHash {
    /**
     * @brief Applies the object to the supplied arguments.
     * @param key Key identifying the stored element.
     * @return Value produced by the operation.
     */
    size_t operator()(const PairKey& key) const {
        size_t h = std::hash<IndexType>{}(key.a_);
        h ^= std::hash<IndexType>{}(key.b_) + 0x9e3779b9U + (h << 6U) + (h >> 2U);
        return h;
    }
};
}

#endif

/**
 * @file weights.h
 * @brief Stores uncapped sparse influences on logical mesh vertices.
 */

#ifndef TS_RIG_BINDING_WEIGHTS_H
#define TS_RIG_BINDING_WEIGHTS_H

#include "rig/armature/bone.h"

#include <vector>

namespace XOS::TS::Rig {

/**
 * @brief One nonnegative bone contribution. Zero is an explicit group membership.
 */
struct Influence {
    /**
     * @brief Index of a bone in the bound armature.
     */
    BoneId bone_ = kNoBone;

    /**
     * @brief Authored contribution in the closed unit interval.
     */
    double weight_ = 0;
};

/**
 * @brief Sparse row. Bound rows are sorted and contain at most one entry per bone.
 */
using Weights = std::vector<Influence>;

}

#endif

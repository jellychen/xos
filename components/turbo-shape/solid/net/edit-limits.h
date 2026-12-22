/**
 * @file edit-limits.h
 * @brief Sets the movement and continuity requirements of a batch.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_EDIT_LIMITS_H
#define TS_SOLID_NET_EDIT_LIMITS_H

#include <cstddef>

namespace XOS::TS::Solid {

/**
 * @brief Continuity policy for edges meeting a rebuilt face.
 */
enum class NetContinuity {
    /**
     * @brief Preserve the measured order up to curvature continuity.
     */
    KEEP,

    /**
     * @brief Allow tangency and curvature changes but require a closed boundary.
     */
    G0
};

/**
 * @brief Limits shared by all faces in one transaction.
 */
struct EditLimits {
    /**
     * @brief Maximum certified movement in model units.
     */
    double tolerance_ = 0.;

    /**
     * @brief Default guard preserves the measured order across each shared edge.
     */
    NetContinuity continuity_ = NetContinuity::KEEP;
};

}

#endif

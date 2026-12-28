/**
 * @file bridge.h
 * @brief Describes the open result of a two-chain blend.
 * @details Adapted from SolidCraft bridge. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_BRIDGE_H
#define TS_SOLID_HELD_BRIDGE_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Selects how to interpolate a pair of planar boundary rails.
 */
enum class BridgeMethod {
    /**
     * @brief Use boundary derivatives for matching single-edge contacts, stations otherwise.
     */
    AUTOMATIC,
    /**
     * @brief Preserve the cubic station interpolation and relative crown used by SolidCraft.
     */
    STATIONS
};

/**
 * @brief A single unstitched sheet with the first boundary at V = 0.
 */
struct BridgeSheet {
    /**
     * @brief Unit-square tensor with U along each chain and V between the two chains.
     */
    Surface surface_;

    /**
     * @brief Largest distance to the corresponding chain at 257 stations per side.
     * @details A sampled measurement, not an upper bound between samples.
     */
    double gap_ = 0.;
};

}

#endif

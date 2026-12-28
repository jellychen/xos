/**
 * @file path-fan.h
 * @brief Small adjacency row used by the conservative reachability proof.
 */

#ifndef TS_SCULPTER_STROKE_PATH_FAN_H
#define TS_SCULPTER_STROKE_PATH_FAN_H

#include <array>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Retain up to eight outgoing edges, never truncating the exact walk.
 */
struct PathFan {
    /**
     * @brief Candidate indices and upward-rounded edge lengths in model units.
     */
    std::array<unsigned, 8> neighbors_;
    std::array<float, 8>    lengths_;
    /**
     * @brief Number of populated entries in both arrays.
     */
    unsigned count_ = 0;
};

}

#endif

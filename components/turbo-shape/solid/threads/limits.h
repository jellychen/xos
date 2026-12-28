/**
 * @file limits.h
 * @brief Holds diameter limits for a thread tolerance class.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_LIMITS_H
#define TS_SOLID_THREADS_LIMITS_H

#include "size.h"

#include <array>
#include <optional>

namespace XOS::TS::Solid::Threads {

/**
 * @brief Lower and upper limits in one consistent length unit.
 */
using Bounds = std::array<std::optional<double>, 2>;

/**
 * @brief Diameter intervals for one side. Pass millimetres to geometry functions.
 */
struct Limits {
    /**
     * @brief Side to which the limits apply.
     */
    Side side_ = Side::EXTERNAL;

    /**
     * @brief Major, pitch and minor diameter intervals. Empty endpoints are unbounded.
     */
    Bounds major_{}, pitch_{}, minor_{};
};

}

#endif

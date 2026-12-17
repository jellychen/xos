/**
 * @file boundary.cc
 * @brief Enforces the representable range of offsets before publishing a new loop.
 */

#include "boundary.h"

#include <limits>
#include <stdexcept>

namespace XOS::TS::Detail {

/**
 * @brief Records the end of the current boundary in the corner buffer.
 * @throws std::length_error Too many polygon corners.
 */
void Boundary::CloseLoop() {
    if (corners_.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("Too many polygon corners");
    }
    offsets_.push_back(static_cast<std::uint32_t>(corners_.size()));
}
}

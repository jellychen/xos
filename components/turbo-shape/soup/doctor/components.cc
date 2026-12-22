/**
 * @file components.cc
 * @brief Unifies incident corner sets while retaining their first slot.
 */

#include "components.h"

#include <algorithm>
#include <numeric>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Creates one independent component per corner or polygon.
 * @param count Number of entries.
 */
Components::Components(size_t count) : roots_(count) {
    std::iota(roots_.begin(), roots_.end(), 0u);
}

/**
 * @brief Compresses the path to the first incident corner.
 * @param id Original entry.
 * @return Canonical component number.
 */
uint32_t Components::Find(uint32_t id) {
    uint32_t root = id;
    while (root != roots_[root]) {
        root = roots_[root];
    }
    while (id != root) {
        const auto next = roots_[id];
        roots_[id]      = root;
        id              = next;
    }
    return root;
}

/**
 * @brief Unifies two endpoint fans or contact regions.
 * @param a First entry.
 * @param b Second entry.
 */
void Components::Join(uint32_t a, uint32_t b) {
    a                      = Find(a);
    b                      = Find(b);
    roots_[std::max(a, b)] = std::min(a, b);
}

}

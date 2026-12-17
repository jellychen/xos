/**
 * @file sets.h
 * @brief Path compression for contact groups, seam endpoints and connected shells.
 */

#ifndef TS_SURFACE_DOCTOR_SETS_H
#define TS_SURFACE_DOCTOR_SETS_H

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <vector>

namespace XOS::TS::Surface::Doctor::Detail {

/**
 * @brief Keeps the smallest original index as the deterministic representative of each set.
 */
class Sets final {
public:

    /**
     * @brief Starts with one independent set per element.
     * @param size Number of original slots.
     */
    explicit Sets(size_t size) : parent_(size) {
        std::iota(parent_.begin(), parent_.end(), size_t{0});
    }

    /**
     * @brief Compresses the path while walking up the parent chain.
     * @param index Original slot.
     * @return Smallest slot in the component.
     */
    size_t Find(size_t index) {
        while (parent_[index] != index) {
            parent_[index] = parent_[parent_[index]];
            index          = parent_[index];
        }
        return index;
    }

    /**
     * @brief Joins two components without invalidating any existing index.
     * @param a First element slot.
     * @param b Second element slot.
     */
    void Join(size_t a, size_t b) {
        a                       = Find(a);
        b                       = Find(b);
        parent_[std::max(a, b)] = std::min(a, b);
    }

private:

    /**
     * @brief Parent slots, with roots pointing to themselves.
     */
    std::vector<size_t> parent_;
};

}

#endif

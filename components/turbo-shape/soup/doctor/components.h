/**
 * @file components.h
 * @brief Partitions corners and face contacts without constructing halfedges.
 */

#ifndef TS_SOUP_DOCTOR_COMPONENTS_H
#define TS_SOUP_DOCTOR_COMPONENTS_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Disjoint sets whose earliest corner owns each reconstructed vertex.
 */
class Components {
public:

    /**
     * @brief Creates one independent component per corner or polygon.
     * @param count Number of entries.
     */
    explicit Components(size_t count);

    /**
     * @brief Compresses the path to the first incident corner.
     * @param id Original entry.
     * @return Canonical component number.
     */
    uint32_t Find(uint32_t id);

    /**
     * @brief Unifies two endpoint fans or contact regions.
     * @param a First entry.
     * @param b Second entry.
     */
    void Join(uint32_t a, uint32_t b);

private:

    /**
     * @brief One parent index per submitted entry.
     */
    std::vector<uint32_t> roots_;
};

}

#endif

/**
 * @file remap-properties.h
 * @brief Attribute remapping for topological reconstruction and component extraction.
 */

#ifndef TS_SURFACE_REMAP_PROPERTIES_H
#define TS_SURFACE_REMAP_PROPERTIES_H

#include "properties.h"

#include <span>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Gathers custom columns into a newly built domain, leaving connectivity untouched.
 * @param source Original property storage.
 * @param destination Private domain with all built-in columns already bound.
 * @param sources Original element slot for each destination slot in order.
 * @throws std::length_error If the destination layout does not match the mapping.
 * @throws std::out_of_range If a referenced source slot does not exist.
 */
void RemapProperties(
    const PropertyContainer& source,
    PropertyContainer*       destination,
    std::span<const size_t>  sources);

}

#endif

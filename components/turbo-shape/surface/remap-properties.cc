/**
 * @file remap-properties.cc
 * @brief Preserves paged custom properties across changes to element numbering.
 */

#include "remap-properties.h"

#include <limits>
#include <stdexcept>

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
    std::span<const size_t>  sources) {
    if (destination->size() != sources.size() ||
        sources.size() > std::numeric_limits<size_t>::max() - source.size()) {
        throw std::length_error("Invalid remapped property layout");
    }

    for (const size_t slot : sources) {
        if (slot >= source.size()) {
            throw std::out_of_range("Mapped property source is unavailable");
        }
    }

    for (const auto& property : source.Arrays()) {
        if (destination->Exists(property->Name())) {
            continue;
        }
        std::unique_ptr<BasePropertyArray> copy(property->Clone());

        /*
         * Tail staging prevents a reordered corner from overwriting a later source slot.
         */
        copy->resize(source.size() + sources.size());
        for (size_t index = 0U; index < sources.size(); ++index) {
            copy->Copy(sources[index], source.size() + index);
        }

        for (size_t index = 0U; index < sources.size(); ++index) {
            copy->Copy(source.size() + index, index);
        }
        copy->resize(sources.size());
        destination->Arrays().push_back(std::move(copy));
    }
}

}

/**
 * @file part.h
 * @brief Describes a reusable definition in a product structure.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_ASM_PART_H
#define TS_SOLID_ASM_PART_H

#include "occurrence.h"

#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief A named definition with local solids and ordered child occurrences.
 * @details Bodies are indices in the owning Geometry. Children reference its parts by index.
 */
struct Part {
    /**
     * @brief Product name in the source document.
     */
    std::string name_;

    /**
     * @brief Local solid definitions and uses of other parts, in traversal order.
     */
    std::vector<std::size_t> bodies_;
    std::vector<Occurrence>  children_;
};

}

#endif

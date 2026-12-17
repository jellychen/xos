/**
 * @file color-named-list.h
 * @brief Color named list for geometry primitives.
 */

#ifndef TS_BASE_MATH_COLOR_NAMED_LIST_H
#define TS_BASE_MATH_COLOR_NAMED_LIST_H

#include "base/require.h"
#include "color.h"

namespace XOS::TS::Math {

/**
 * @brief Color named list for geometry.
 */
class ColorNamedList final {
public:

    /**
     * @brief Retrieves the requested color named list value.
     * @param name Property or resource name.
     * @return Value stored at the requested location.
     */
    static Color Get(const char* name);
};

}

#endif

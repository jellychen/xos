/**
 * @file path-data.h
 * @brief SVG path data conversion to native geometry.
 */

#ifndef XOS_PICASSO_SVG_PATH_DATA_H
#define XOS_PICASSO_SVG_PATH_DATA_H

#include "../geometry/path.h"

#include <string_view>

namespace XOS::Picasso::Detail {

/**
 * @brief Parses absolute and relative forms of all SVG path commands.
 * @param source Contents of the path's d attribute.
 * @return Retained geometry with arcs and quadratic commands represented as cubics.
 */
[[nodiscard]] Path ParseSvgPath(std::string_view source);

}

#endif

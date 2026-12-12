/**
 * @file convert.h
 * @brief Convert shared Picasso paths to the private single-precision geometry format.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CONVERT_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CONVERT_H

#include "../path.h"
#include "storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Round each source control once before contour processing.
 * @param path Picasso command stream.
 * @param rule Requested fill convention.
 * @return Geometry in device or local coordinates, matching the input space.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
ContourPath Convert(const Path& path, FillRule rule);
}
#endif

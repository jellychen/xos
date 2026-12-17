/**
 * @file require.h
 * @brief Opaque conversion endpoints keep volume and boolean backends out of mesh headers.
 */

#ifndef TS_CONVERT_REQUIRE_H
#define TS_CONVERT_REQUIRE_H

#include <memory>

namespace XOS::TS {
class Soup;
class CsgPolygon;
class Bvh;
class ConvexHull;
class Voxels;

namespace Surface {
class Mesh;
}
}

#endif

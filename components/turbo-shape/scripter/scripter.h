/**
 * @file scripter.h
 * @brief Registers the enabled modeling components with a host-owned Python interpreter.
 */

#ifndef TS_SCRIPTER_SCRIPTER_H
#define TS_SCRIPTER_SCRIPTER_H

#ifdef TS_HAS_SCRIPTER
#include <components/interpreter-py/interpreter.h>

#include <string_view>

namespace XOS::TS {

class Soup;
class CsgPolygon;
class Bvh;
class ConvexHull;
class Voxels;
class Tris;

namespace Surface {
class Mesh;
}

namespace Scripter {

/**
 * @brief Native classes used by a host to share existing kernel objects with Python.
 * @details Keep only the handles needed by the host. Registered functions retain their own
 *          copies. Synchronize direct C++ edits with Python use of the same instance.
 */
struct Types {
#ifdef TS_HAS_SOUP
    /**
     * @brief Polygon buffers and per-corner attributes.
     */
    Python::Class<Soup> soup_;
#endif

#ifdef TS_HAS_SURFACE
    /**
     * @brief Halfedge surfaces, including COW snapshots.
     */
    Python::Class<Surface::Mesh> mesh_;
#endif

#ifdef TS_HAS_BOOLEAN
    /**
     * @brief Validated operands of solid set operations.
     */
    Python::Class<CsgPolygon> solid_;
#endif

#ifdef TS_HAS_BVH
    /**
     * @brief Spatial index for closest point and ray queries.
     */
    Python::Class<Bvh> tree_;

    /**
     * @brief Convex hull with indexed triangles.
     */
    Python::Class<ConvexHull> hull_;
#endif

#ifdef TS_HAS_VOXELS
    /**
     * @brief Signed distance volume.
     */
    Python::Class<Voxels> grid_;
#endif

#ifdef TS_HAS_TRIS
    /**
     * @brief Indexed triangle buffers.
     */
    Python::Class<Tris> tris_;
#endif
};

/**
 * @brief Registers one importable package hierarchy in an existing interpreter.
 * @param interpreter Owner of the package names and their import-cache entries.
 * @param name Unused package name, optionally including dotted parents.
 * @return Native class handles for wrapping existing shared instances.
 * @throws std::exception For a name conflict or an interpreter error.
 * @code
 * XOS::Python::Interpreter vm;
 * auto types = XOS::TS::Scripter::Bind(vm);
 * vm.Run("from turbo_shape import soup\nmesh = soup.cube(2)");
 * @endcode
 */
Types Bind(Python::Interpreter& interpreter, std::string_view name = "turbo_shape");

}
}
#endif

#endif

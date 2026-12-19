/**
 * @file scripter.cc
 * @brief Creates native class handles once and shares them across the enabled packages.
 */

#include "scripter.h"

#include "modules.h"

#ifdef TS_HAS_SOUP
#include "soup/soup.h"
#endif
#ifdef TS_HAS_SURFACE
#include "surface/mesh.h"
#endif
#ifdef TS_HAS_BOOLEAN
#include "boolean/csg-polygon.h"
#endif
#ifdef TS_HAS_BVH
#include "bvh/bvh.h"
#include "bvh/convex-hull.h"
#endif
#ifdef TS_HAS_VOXELS
#include "voxels/voxels.h"
#endif
#ifdef TS_HAS_TRIS
#include "tris/tris.h"
#endif

#include <algorithm>
#include <string>

namespace XOS::TS::Scripter {

/**
 * @brief Installs kernel classes and operations under one import root.
 * @param interpreter Host context owning the package registrations.
 * @param name Dotted root package name.
 * @return Class handles that can wrap existing C++ objects.
 * @throws std::exception For a reserved name or a registration failure.
 */
Types Bind(Python::Interpreter& interpreter, std::string_view name) {
    using namespace Detail;

    /*
     * Hold the interpreter lock across all related definitions. Rebinding would
     * create new Python types for objects that earlier scripts still retain.
     */
    const Python::Lock lock;
    const auto         root = interpreter.Package(name);
    if (root.Get("__dict__").CallMethod<bool>("__contains__", "__all__")) {
        throw std::invalid_argument("Python modeling package is already bound");
    }
    const auto               prefix = std::string(name) + ".";
    std::vector<std::string> names;
    const auto               package = [&](std::string_view path) {
        if (path.find('.') == path.npos &&
            std::find(names.begin(), names.end(), path) == names.end()) {
            names.emplace_back(path);
        }
        return interpreter.Package(prefix + std::string(path));
    };

    /*
     * Factories capture just the class they return. No function stores a
     * reference to the stack frame, interpreter or local class table.
     */
    Types types{
#ifdef TS_HAS_SOUP
        .soup_ = package("soup").BindClass<Soup>("Soup"),
#endif
#ifdef TS_HAS_SURFACE
        .mesh_ = package("surface").BindClass<Surface::Mesh>("Mesh"),
#endif
#ifdef TS_HAS_BOOLEAN
        .solid_ = package("boolean").BindClass<CsgPolygon>("Solid"),
#endif
#ifdef TS_HAS_BVH
        .tree_ = package("bvh").BindClass<Bvh>("Tree"),
        .hull_ = package("bvh").BindClass<ConvexHull>("Hull"),
#endif
#ifdef TS_HAS_VOXELS
        .grid_ = package("voxels").BindClass<Voxels>("Grid"),
#endif
#ifdef TS_HAS_TRIS
        .tris_ = package("tris").BindClass<Tris>("Tris"),
#endif
    };
    BindBase(package("base"));
#ifdef TS_HAS_TESSELLATION
    BindTessellation(package("tessellation"));
#endif
#ifdef TS_HAS_SOUP
    BindSoup(package("soup"), types);
    BindSoupIo(package("soup.io"), types);
#endif
#ifdef TS_HAS_SURFACE
    BindSurface(package("surface"), types);
    BindSurfaceDoctor(package("surface.doctor"), types);
#endif
#ifdef TS_HAS_MODIFIER
    BindSurfaceModifier(package("surface.modifier"), types);
#endif
#ifdef TS_HAS_BOOLEAN
    BindBoolean(package("boolean"), types);
#endif
#if defined(TS_HAS_SURFACE) && defined(TS_HAS_BOOLEAN)
    BindSurfaceBoolean(package("surface.boolean"), types);
#endif
#ifdef TS_HAS_BVH
    BindBvh(package("bvh"), types);
#endif
#ifdef TS_HAS_SUBDIVISION
    BindSubdivision(package("subdivision"), types);
#endif
#ifdef TS_HAS_LATHE
    BindLathe(package("lathe"), types);
#endif
#ifdef TS_HAS_VOXELS
    BindVoxels(package("voxels"), types);
#endif
#ifdef TS_HAS_TRIS
    BindTris(package("tris"), types);
#endif
#ifdef TS_HAS_CONVERT
    BindConvert(package("convert"), types);
#endif
#ifdef TS_HAS_UV_UNFOLD
    BindUnfold(package("unfold"), types);
#endif
#ifdef TS_HAS_SCULPTER
    BindSculpter(package("sculpter"), types);
#endif

    /*
     * Export only the top-level subpackages. Nested modules are available
     * on their parents and through ordinary dotted imports.
     */
    std::sort(names.begin(), names.end());
    root.Set("__all__", names);
    return types;
}

}

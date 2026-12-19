/**
 * @file modules.h
 * @brief Declares per-component registration functions and shared Python argument checks.
 */

#ifndef TS_SCRIPTER_MODULES_H
#define TS_SCRIPTER_MODULES_H

#include "scripter.h"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Scripter::Detail {

namespace Py = XOS::Python;

using Point   = std::array<float, 3>;
using Points  = std::vector<Point>;
using Face    = std::vector<uint32_t>;
using Faces   = std::vector<Face>;
using Polygon = std::shared_ptr<Soup>;
using Mesh    = std::shared_ptr<Surface::Mesh>;

/**
 * @brief Rejects surplus, repeated or unknown parameters in a variable signature.
 * @param args Remaining positional and keyword arguments.
 * @param names Accepted parameters in positional order.
 * @throws std::invalid_argument On an unexpected argument.
 */
void CheckArguments(const Py::Arguments& args, std::initializer_list<std::string_view> names);

/**
 * @brief Checks a positive model-space measurement before passing it to native code.
 * @param value Distance or scale.
 * @return Unchanged input.
 * @throws std::invalid_argument For nonfinite, negative or zero values.
 */
float Positive(float value);

/**
 * @brief Checks that all coordinates are finite.
 * @param point Python sequence converted to three components.
 * @return Native vector in model units.
 * @throws std::invalid_argument For nonfinite coordinates.
 */
glm::vec3 Vector(const Point& point);

/**
 * @brief Checks a packed polygon index layout before any unchecked array access.
 * @param points Input positions.
 * @param faces Ordered zero-based vertex rings.
 * @return Total number of corners.
 * @throws std::exception For empty geometry, short rings, bad indices or excessive sizes.
 */
size_t CheckPolygons(const Points& points, const Faces& faces);

/**
 * @brief Issues a native operation error without passing a null pointer to another module.
 * @param type Python class handle for the kernel object.
 * @param result Native operation result.
 * @param message Operation-specific failure message.
 * @return Python object sharing ownership of the result.
 * @throws std::runtime_error When the kernel rejected the operation.
 */
template <class T>
Py::Object Wrap(const Py::Class<T>& type, std::shared_ptr<T> result, const char* message) {
    if (!result) {
        throw std::runtime_error(message);
    }
    return type.Wrap(std::move(result));
}

#ifdef TS_HAS_SOUP
/**
 * @brief Checks incidence and unintended triangle contacts before returning a modeled soup.
 * @param mesh Candidate, borrowed for the duration of the check.
 * @param closed Require a solid with no boundary.
 * @return True for an embedded manifold meeting the requested boundary policy.
 */
bool IsEmbedded(const Soup& mesh, bool closed);

/**
 * @brief Publishes a newly modeled solid only after the independent embedding check.
 * @param type Registered polygon type.
 * @param mesh Independent candidate.
 * @return Python object owning the validated solid.
 * @throws std::runtime_error For missing, open or intersecting results.
 */
Py::Object SolidSoup(const Py::Class<Soup>& type, Polygon mesh);
#endif

/**
 * @brief Registers the base operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @throws std::exception If registration fails.
 */
void BindBase(const Py::Object& module);

#ifdef TS_HAS_TESSELLATION
/**
 * @brief Registers the tessellation operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @throws std::exception If registration fails.
 */
void BindTessellation(const Py::Object& module);
#endif

#ifdef TS_HAS_SOUP
/**
 * @brief Registers the soup operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindSoup(const Py::Object& module, Types& types);

/**
 * @brief Registers the soup.io operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindSoupIo(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_SURFACE
/**
 * @brief Validates a closed surface produced on a private branch.
 * @param type Surface class of the active package.
 * @param mesh Independent result of a modeling operation.
 * @return Python handle retaining the certified surface.
 * @throws std::runtime_error For an incomplete, open or intersecting surface.
 */
Py::Object SolidSurface(const Py::Class<Surface::Mesh>& type, Mesh mesh);

/**
 * @brief Registers the surface operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindSurface(const Py::Object& module, Types& types);

/**
 * @brief Registers the surface.doctor operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindSurfaceDoctor(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_MODIFIER
/**
 * @brief Registers the surface.modifier operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindSurfaceModifier(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_BOOLEAN
/**
 * @brief Registers the boolean operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindBoolean(const Py::Object& module, Types& types);
#endif

#if defined(TS_HAS_SURFACE) && defined(TS_HAS_BOOLEAN)
/**
 * @brief Registers the surface.boolean operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindSurfaceBoolean(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_BVH
/**
 * @brief Registers the bvh operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindBvh(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_SUBDIVISION
/**
 * @brief Registers the subdivision operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindSubdivision(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_LATHE
/**
 * @brief Registers the lathe operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindLathe(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_VOXELS
/**
 * @brief Registers the voxels operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindVoxels(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_TRIS
/**
 * @brief Registers the tris operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindTris(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_CONVERT
/**
 * @brief Registers the convert operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindConvert(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_UV_UNFOLD
/**
 * @brief Registers the unfold operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindUnfold(const Py::Object& module, Types& types);
#endif

#ifdef TS_HAS_SCULPTER
/**
 * @brief Registers the sculpter operations available in this build.
 * @param module Python package receiving the functions and classes.
 * @param types Native class handles shared across packages.
 * @throws std::exception If registration fails.
 */
void BindSculpter(const Py::Object& module, Types& types);
#endif

}

#endif

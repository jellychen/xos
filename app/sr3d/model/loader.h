/**
 * @file loader.h
 * @brief Transfer a fully decoded local mesh to one document's UI thread.
 */

#ifndef APP_SR3D_MODEL_LOADER_H
#define APP_SR3D_MODEL_LOADER_H

#include "primitive.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace XOS::Nerion {
class Geometry;
class Texture;
}

namespace XOS::TS {
class Soup;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief File extensions recognized by Turbo Shape's SoupIO::LoadFile.
 */
inline constexpr std::array kModelExtensions = {
    "stl",
    "obj",
    "3mf",
    "ply",
    "off",
    "glb",
    "gltf",
    "amf",
    "step",
    "stp",
    "igs",
    "iges",
    "dxf",
    "vrml",
    "wrl",
    "x3d",
    "vtk",
    "srl"};

/**
 * @brief An immutable polygon source and its centered, indexed display mesh.
 *        A missing geometry indicates a failed load. The previous scene stays active.
 */
struct ModelImport {
    std::shared_ptr<const TS::Soup>         source_;
    std::shared_ptr<const Nerion::Geometry> geometry_;
    std::string                             filename_;
    std::string                             name_;
    std::string                             error_;
    std::array<float, 3>                    extents_{};
    std::uintmax_t                          file_bytes_ = 0;
    std::size_t                             vertices_   = 0;
    std::size_t                             triangles_  = 0;
    /** @brief Display-only image, excluded from mesh statistics and print output. */
    std::shared_ptr<const Nerion::Texture> reference_;
    bool                                   reference_failed_ = false;
    std::shared_ptr<const struct MeshVersion> exact_;
};

/**
 * @brief Decode on a worker without touching any live UI, renderer or graphics device.
 * @param path Selected local file.
 * @return Completed immutable mesh or a failure diagnostic.
 */
[[nodiscard]] ModelImport LoadModel(const std::filesystem::path& path);

/** @brief Shared per-axis raster bound for native import and project restore. */
inline constexpr int kReferenceLimit = 4096;

/** @brief Decode a reference image without adding printable triangles. */
[[nodiscard]] ModelImport LoadReference(const std::filesystem::path& path);

/** @brief Restore the same aspect-correct guide from embedded project pixels. */
[[nodiscard]] ModelImport MakeReference(const std::shared_ptr<const Nerion::Texture>& image);

/**
 * @brief A validated mesh accepted by its owning document.
 */
struct ModelOpened {
    ModelImport model_;
};

/**
 * @brief Append one built-in mesh without resetting the document camera.
 */
struct PrimitiveAdded {
    ModelImport model_;
};

/**
 * @brief Build a Z-up polygonal primitive through Turbo Shape.
 * @param spec Dimensions and resolution for a single generator.
 * @return Centered display geometry and source polygons.
 */
[[nodiscard]] ModelImport MakePrimitive(const Primitive& spec);

}
#endif

/**
 * @file convert.cc
 * @brief Registers only conversions whose source and destination are present in this kernel.
 */

#include "modules.h"

#include "convert/convert.h"

#ifdef TS_HAS_SOUP
#include "soup/soup.h"
#endif
#ifdef TS_HAS_SURFACE
#include "surface/algorithms/intersections.h"
#include "surface/algorithms/subdivision-uv.h"
#include "surface/mesh.h"
#include "surface/operator/face/op.h"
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

#include <algorithm>
#include <cmath>

namespace XOS::TS::Scripter::Detail {

namespace {

#if defined(TS_HAS_SOUP) && defined(TS_HAS_SURFACE)
/**
 * @brief Aligns polygon corner samples with incoming halfedges after a loop rotation.
 * @param source Checked polygon data with optional vertex and corner UVs.
 * @param mesh Unpublished surface with matching face and vertex numbers.
 * @throws std::runtime_error For an inconsistent conversion or invalid texture channel.
 */
void ImportUV(const Soup& source, Surface::Mesh& mesh) {
    if (!source.HasUV()) {
        return;
    }

    /*
     * Each face may start on a different edge after halfedge construction.
     * Match the first vertex once, then follow the ring in linear time.
     */
    const auto             uv = source.FacesVerticesUv().View();
    std::vector<glm::vec2> corners;
    if (!uv.empty()) {
        const auto indices = source.FacesIndices().View();
        const auto starts  = source.FacesVerticesStart().View();
        size_t     offset  = 0;
        corners.reserve(uv.size());
        for (auto face : mesh.Faces()) {
            if (!starts.empty()) {
                offset = starts[face.Index()];
            }
            const auto count = source.FacesVerticesCount()[face.Index()];
            const auto ring  = indices.subspan(offset, count);
            const auto first = mesh.ToVertex(mesh.GetHalfedge(face)).Index();
            size_t     i     = std::find(ring.begin(), ring.end(), first) - ring.begin();
            for (auto halfedge : mesh.Halfedges(face)) {
                if (i == count || mesh.ToVertex(halfedge).Index() != ring[i]) {
                    throw std::runtime_error("unexpected corner order during UV transfer");
                }
                corners.push_back(uv[offset + i]);
                i = i + 1 == count ? 0 : i + 1;
            }
            offset += count;
        }
    }
    if (!Surface::SetSubdivisionUV(mesh, {source.VerticesUv().View(), corners})) {
        throw std::runtime_error("surface UV transfer failed");
    }
}

/**
 * @brief Exports the two default texture domains in the same order as the native converter.
 * @param mesh Source with possibly sparse live element indices.
 * @param target Dense polygon result with matching vertex and face counts.
 */
void ExportUV(const Surface::Mesh& mesh, Soup& target) {
    if (const auto uv = mesh.GetVertexProperty<glm::vec2>("v:topo:uv")) {
        target.VerticesUv().Resize(mesh.VerticesCount());
        size_t i = 0;
        for (auto vertex : mesh.Vertices()) {
            target.VerticesUv().At(i++) = uv[vertex];
        }
    }
    if (const auto uv = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv")) {
        target.FacesVerticesUv().Resize(target.FacesIndices().Count());
        size_t i = 0;
        for (auto face : mesh.Faces()) {
            for (auto side : mesh.Halfedges(face)) {
                target.FacesVerticesUv().At(i++) = uv[side];
            }
        }
    }
}
#endif

#ifdef TS_HAS_VOXELS

/**
 * @brief Rejects incomplete voxelization before publishing the grid.
 * @param type Native grid class.
 * @param grid Independently rasterized volume.
 * @return Owning script handle.
 * @throws std::runtime_error For an empty or missing volume.
 */
Py::Object VolumeGrid(const Py::Class<Voxels>& type, std::shared_ptr<Voxels> grid) {
    if (!grid || grid->Empty()) {
        throw std::runtime_error("voxelization failed");
    }
    return type.Wrap(std::move(grid));
}

#endif

}

/**
 * @brief Binds native representation changes without intermediate Python arrays.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindConvert(const Py::Object& module, Types& types) {
#ifdef TS_HAS_SOUP
#ifdef TS_HAS_SURFACE
    module.Bind(
        "soup_to_surface",
        [type = types.mesh_](const std::shared_ptr<Soup>& source, const Py::Arguments& args) {
            CheckArguments(args, {"closed"});
            const bool closed = args.GetOr(0, "closed", true);
            if (!IsEmbedded(*source, closed)) {
                throw std::invalid_argument("invalid soup or unexpected boundary");
            }
            auto result = Convert::SoupConversion::ToMesh(source.get());
            if (!result || result->FacesCount() != source->FacesCount() ||
                result->VerticesCount() != source->VerticesCount() ||
                !Surface::IsManifoldWithoutIntersections(*result, closed)) {
                throw std::runtime_error("surface conversion would drop or damage geometry");
            }
            ImportUV(*source, *result);
            return type.Wrap(std::move(result));
        });
#endif
#ifdef TS_HAS_BOOLEAN
    module.Bind("soup_to_solid", [type = types.solid_](const std::shared_ptr<Soup>& source) {
        if (!IsEmbedded(*source, true)) {
            throw std::invalid_argument("expected a closed embedded soup");
        }
        return Wrap(
            type,
            Convert::SoupConversion::ToCsgPolygon(source.get()),
            "soup to solid conversion failed");
    });
#endif
#ifdef TS_HAS_VOXELS
    module.Bind(
        "soup_to_voxels",
        [type = types.grid_](
            const std::shared_ptr<Soup>& source, float voxelSize, const Py::Arguments& args) {
            CheckArguments(args, {"band"});
            const float band = Positive(args.GetOr(0, "band", 3.f));
            if (!IsEmbedded(*source, true)) {
                throw std::invalid_argument("expected a closed embedded soup");
            }
            return VolumeGrid(
                type, Convert::SoupConversion::ToVoxels(source.get(), Positive(voxelSize), band));
        });
#endif
#endif

#ifdef TS_HAS_SURFACE
#ifdef TS_HAS_SOUP
    module.Bind(
        "surface_to_soup", [type = types.soup_](const std::shared_ptr<Surface::Mesh>& source) {
            auto result = Convert::SurfaceMesh::ToSoup(source.get());
            if (!result || result->FacesCount() != source->FacesCount() ||
                result->VerticesCount() != source->VerticesCount() || !result->Check()) {
                throw std::runtime_error("polygon conversion would drop or damage geometry");
            }
            ExportUV(*source, *result);
            return SolidSoup(type, std::move(result));
        });
#endif
#ifdef TS_HAS_BVH
    module.Bind(
        "surface_to_bvh", [type = types.tree_](const std::shared_ptr<Surface::Mesh>& source) {
            auto triangles = source->MakeSnapshot();
            if (!Surface::FaceOps::OP(triangles).Triangulate()) {
                throw std::runtime_error("incomplete BVH triangulation");
            }
            return Wrap(
                type,
                Convert::SurfaceMesh::ToBvh(triangles.get()),
                "surface BVH construction failed");
        });

    module.Bind(
        "surface_to_hull", [type = types.hull_](const std::shared_ptr<Surface::Mesh>& source) {
            return Wrap(
                type,
                Convert::SurfaceMesh::ToConvex(source.get()),
                "surface to hull conversion failed");
        });
#endif
#ifdef TS_HAS_BOOLEAN
    module.Bind(
        "surface_to_solid", [type = types.solid_](const std::shared_ptr<Surface::Mesh>& source) {
            if (!Surface::IsManifoldWithoutIntersections(*source, true)) {
                throw std::invalid_argument("expected a closed embedded surface");
            }
            return Wrap(
                type,
                Convert::SurfaceMesh::ToCsgPolygon(source.get()),
                "surface to solid conversion failed");
        });
#endif
#ifdef TS_HAS_VOXELS
    module.Bind(
        "surface_to_voxels",
        [type = types.grid_](
            const std::shared_ptr<Surface::Mesh>& source,
            float                                 voxelSize,
            const Py::Arguments&                  args) {
            CheckArguments(args, {"band"});
            const float band = Positive(args.GetOr(0, "band", 3.f));
            if (!Surface::IsManifoldWithoutIntersections(*source, true)) {
                throw std::invalid_argument("expected a closed embedded surface");
            }
            return VolumeGrid(
                type, Convert::SurfaceMesh::ToVoxel(source.get(), Positive(voxelSize), band));
        });
#endif
#endif

#ifdef TS_HAS_BVH
    module.Bind("hull_to_bvh", [type = types.tree_](const std::shared_ptr<ConvexHull>& source) {
        return Wrap(type, Convert::Convex::ToBvh(source.get()), "hull to bvh conversion failed");
    });
#ifdef TS_HAS_SOUP
    module.Bind("hull_to_soup", [type = types.soup_](const std::shared_ptr<ConvexHull>& source) {
        return SolidSoup(type, Convert::Convex::ToSoup(source.get()));
    });
#endif
#ifdef TS_HAS_SURFACE
    module.Bind("hull_to_surface", [type = types.mesh_](const std::shared_ptr<ConvexHull>& source) {
        return SolidSurface(type, Convert::Convex::ToMesh(source.get()));
    });
#endif
#ifdef TS_HAS_BOOLEAN
    module.Bind("hull_to_solid", [type = types.solid_](const std::shared_ptr<ConvexHull>& source) {
        return Wrap(
            type, Convert::Convex::ToCsgPolygon(source.get()), "hull to solid conversion failed");
    });
#endif
#ifdef TS_HAS_VOXELS
    module.Bind(
        "hull_to_voxels",
        [type = types.grid_](
            const std::shared_ptr<ConvexHull>& source, float voxelSize, const Py::Arguments& args) {
            CheckArguments(args, {"band"});
            const float band = Positive(args.GetOr(0, "band", 3.f));
            return VolumeGrid(
                type, Convert::Convex::ToVoxel(source.get(), Positive(voxelSize), band));
        });
#endif
#endif

#ifdef TS_HAS_BOOLEAN
#ifdef TS_HAS_BVH
    module.Bind("solid_to_hull", [type = types.hull_](const std::shared_ptr<CsgPolygon>& source) {
        return Wrap(
            type,
            Convert::PolygonConversion::ToConvex(source.get()),
            "solid to hull conversion failed");
    });
#endif
#ifdef TS_HAS_SOUP
    module.Bind("solid_to_soup", [type = types.soup_](const std::shared_ptr<CsgPolygon>& source) {
        return SolidSoup(type, Convert::PolygonConversion::ToSoup(source.get()));
    });
#endif
#ifdef TS_HAS_SURFACE
    module.Bind(
        "solid_to_surface", [type = types.mesh_](const std::shared_ptr<CsgPolygon>& source) {
            return SolidSurface(type, Convert::PolygonConversion::ToMesh(source.get()));
        });
#endif
#ifdef TS_HAS_VOXELS
    module.Bind(
        "solid_to_voxels",
        [type = types.grid_](
            const std::shared_ptr<CsgPolygon>& source, float voxelSize, const Py::Arguments& args) {
            CheckArguments(args, {"band"});
            const float band = Positive(args.GetOr(0, "band", 3.f));
            return VolumeGrid(
                type, Convert::PolygonConversion::ToVoxel(source.get(), Positive(voxelSize), band));
        });
#endif
#endif

#ifdef TS_HAS_VOXELS
#ifdef TS_HAS_SOUP
    module.Bind(
        "voxels_to_soup",
        [type = types.soup_](const std::shared_ptr<Voxels>& source, const Py::Arguments& args) {
            CheckArguments(args, {"isovalue"});
            const double level = args.GetOr(0, "isovalue", 0.);
            if (!std::isfinite(level)) {
                throw std::invalid_argument("nonfinite isovalue");
            }
            return SolidSoup(type, Convert::VoxelConversion::ToSoup(source.get(), level));
        });
#endif
#ifdef TS_HAS_SURFACE
    module.Bind(
        "voxels_to_surface",
        [type = types.mesh_](const std::shared_ptr<Voxels>& source, const Py::Arguments& args) {
            CheckArguments(args, {"isovalue"});
            const double level = args.GetOr(0, "isovalue", 0.);
            if (!std::isfinite(level)) {
                throw std::invalid_argument("nonfinite isovalue");
            }
            return SolidSurface(type, Convert::VoxelConversion::ToMesh(source.get(), level));
        });
#endif
#ifdef TS_HAS_BOOLEAN
    module.Bind(
        "voxels_to_solid",
        [type = types.solid_](const std::shared_ptr<Voxels>& source, const Py::Arguments& args) {
            CheckArguments(args, {"isovalue"});
            const double level = args.GetOr(0, "isovalue", 0.);
            if (!std::isfinite(level)) {
                throw std::invalid_argument("nonfinite isovalue");
            }
            return Wrap(
                type,
                Convert::VoxelConversion::ToCsgPolygon(source.get(), level),
                "voxels to solid conversion failed");
        });
#endif
#ifdef TS_HAS_BVH
    module.Bind(
        "voxels_to_hull",
        [type = types.hull_](const std::shared_ptr<Voxels>& source, const Py::Arguments& args) {
            CheckArguments(args, {"isovalue"});
            const double level = args.GetOr(0, "isovalue", 0.);
            if (!std::isfinite(level)) {
                throw std::invalid_argument("nonfinite isovalue");
            }
            return Wrap(
                type,
                Convert::VoxelConversion::ToConvex(source.get(), level),
                "voxels to hull conversion failed");
        });
#endif
#endif
}

}

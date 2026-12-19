/**
 * @file soup.cc
 * @brief Builds, checks and edits packed polygon meshes without exposing mutable buffers.
 */

#include "modules.h"

#include "soup/embedded/shapes.h"
#include "soup/packed-contact.h"
#include "soup/soup-builder.h"
#include "soup/soup.h"
#include "soup/tess/triangulator.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace XOS::TS::Scripter::Detail {

namespace {

using Coordinates = std::vector<std::array<float, 2>>;

/**
 * @brief Reads logical polygon rings while respecting optional padded face offsets.
 * @param mesh Checked source geometry.
 * @return Zero-based vertex lists in the original winding.
 * @throws std::invalid_argument For inconsistent host buffers.
 */
Faces ReadFaces(const Polygon& mesh) {
    if (!mesh->Check()) {
        throw std::invalid_argument("inconsistent soup buffers");
    }
    const auto indices = mesh->FacesIndices().View();
    const auto starts  = mesh->FacesVerticesStart().View();
    Faces      faces;
    faces.reserve(mesh->FacesCount());
    size_t offset = 0;
    for (auto count : mesh->FacesVerticesCount().View()) {
        if (!starts.empty()) {
            offset = starts[faces.size()];
        }
        const auto row = indices.subspan(offset, count);
        faces.emplace_back(row.begin(), row.end());
        offset += count;
    }
    return faces;
}

/**
 * @brief Constructs an independent polygon buffer with optional face-varying coordinates.
 * @param points Positions in model space.
 * @param faces Ordered rings with zero-based corner indices.
 * @param args Optional corner UVs, boundary policy and vertex UVs.
 * @return A manifold candidate with unique, valid face corners.
 * @throws std::exception For inconsistent geometry or corner attributes.
 */
Polygon Build(const Points& points, const Faces& faces, const Py::Arguments& args) {
    CheckArguments(args, {"corner_uv", "closed", "vertex_uv"});
    const auto  count  = CheckPolygons(points, faces);
    const bool  closed = args.GetOr(1, "closed", true);
    SoupBuilder builder(points.size(), count, faces.size());
    auto*       position = builder.Vertices();
    for (const auto& p : points) {
        position = std::copy(p.begin(), p.end(), position);
    }
    auto* corner = builder.FacesIndices();
    for (size_t i = 0; i < faces.size(); ++i) {
        builder.FacesIndicesCount()[i] = uint32_t(faces[i].size());
        corner                         = std::copy(faces[i].begin(), faces[i].end(), corner);
    }
    auto result = builder.Create();
    if (!result) {
        throw std::invalid_argument("failed to build indexed polygons");
    }

    /*
     * Keep vertex samples and seam-specific corner samples in separate native
     * domains. Both have to be complete, including positions at a chart cut.
     */
    const auto assign = [](auto& channel, size_t size, const std::optional<Coordinates>& uv) {
        if (!uv) {
            return;
        }
        if (uv->size() != size) {
            throw std::invalid_argument("UV count does not match the selected domain");
        }
        channel.Resize(size);
        for (size_t i = 0; i < size; ++i) {
            const auto [u, v] = (*uv)[i];
            if (!std::isfinite(u) || !std::isfinite(v)) {
                throw std::invalid_argument("nonfinite UV");
            }
            channel.At(i) = {u, v};
        }
    };
    assign(
        result->FacesVerticesUv(),
        count,
        args.GetOr<std::optional<Coordinates>>(0, "corner_uv", {}));
    assign(
        result->VerticesUv(),
        points.size(),
        args.GetOr<std::optional<Coordinates>>(2, "vertex_uv", {}));
    if (!IsEmbedded(*result, closed)) {
        throw std::invalid_argument("invalid polygon surface or unexpected boundary");
    }
    return result;
}

/**
 * @brief Bounds circular sample counts before computing products in the primitive builders.
 * @param slices Segments around a closed ring.
 * @param rows Rows of neighboring rings.
 * @throws std::invalid_argument For insufficient resolution or index overflow.
 */
void CheckGrid(size_t slices, size_t rows) {
    if (slices < 3 || rows < 2 || slices > INT32_MAX / 6 / rows) {
        throw std::invalid_argument("unsupported primitive resolution");
    }
}

}

/**
 * @brief Requires a single fan at every vertex and no unintended contact.
 * @param mesh Polygon geometry to test without populating caches.
 * @param closed Whether open rims must fail the check.
 * @return True when the checked decomposition is embedded.
 */
bool IsEmbedded(const Soup& mesh, bool closed) {
    if (!mesh.Check() || !mesh.IsManifoldSurface(closed)) {
        return false;
    }
    SoupTrianglesIndicesContainer triangles;
    if (!SoupTriangulator::PerformReadOnly(&mesh, &triangles, true, TriangulationMode::CHECKED)) {
        return false;
    }
    const auto& indices = triangles.Indices();
    return TS::Detail::EmbeddedPolygons(
        mesh.Vertices().View(), {indices.Data(), indices.Count()}, 0);
}

/**
 * @brief Blocks missing, open or intersecting solids from reaching the scripting client.
 * @param type Python polygon handle.
 * @param mesh Independently built result.
 * @return Wrapped validated polygon mesh.
 * @throws std::runtime_error When the kernel did not produce an embedded solid.
 */
Py::Object SolidSoup(const Py::Class<Soup>& type, Polygon mesh) {
    if (!mesh || !IsEmbedded(*mesh, true)) {
        throw std::runtime_error("operation did not produce a closed embedded polygon mesh");
    }
    return type.Wrap(std::move(mesh));
}

/**
 * @brief Registers polygon constructors, checked modeling operations and explicit data export.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindSoup(const Py::Object& module, Types& types) {
    types.soup_.Property<&Soup::VerticesCount>("vertex_count")
        .Property<&Soup::FacesCount>("face_count")
        .Property<&Soup::HasUV>("has_uv")
        .Property<&Soup::Empty>("empty")
        .Method<&Soup::IsManifoldSurface>("is_manifold");
    const auto& type = types.soup_;
    module.Bind<&ReadFaces>("faces")
        .Bind(
            "vertices",
            [](const Polygon& mesh) {
                Points result;
                result.reserve(mesh->VerticesCount());
                for (const auto& p : mesh->Vertices().View()) {
                    result.push_back({p.x, p.y, p.z});
                }
                return result;
            })
        .Bind(
            "vertex_uv",
            [](const Polygon& mesh) {
                Coordinates result;
                result.reserve(mesh->VerticesUv().Count());
                for (const auto& p : mesh->VerticesUv().View()) {
                    result.push_back({p.x, p.y});
                }
                return result;
            })
        .Bind(
            "corner_uv",
            [](const Polygon& mesh) {
                Coordinates result;
                const auto  uv = mesh->FacesVerticesUv().View();
                if (uv.empty()) {
                    return result;
                }
                if (!mesh->Check()) {
                    throw std::invalid_argument("inconsistent corner UV buffers");
                }

                /*
                 * Padding slots in host buffers have no corresponding Python face corner.
                 */
                result.reserve(uv.size());
                const auto starts = mesh->FacesVerticesStart().View();
                size_t     offset = 0;
                for (size_t i = 0; i < mesh->FacesCount(); ++i) {
                    if (!starts.empty()) {
                        offset = starts[i];
                    }
                    const auto count = mesh->FacesVerticesCount()[i];
                    for (const auto& p : uv.subspan(offset, count)) {
                        result.push_back({p.x, p.y});
                    }
                    offset += count;
                }
                return result;
            })
        .Bind(
            "is_embedded",
            [](const Polygon& mesh, const Py::Arguments& args) {
                CheckArguments(args, {"closed"});
                return IsEmbedded(*mesh, args.GetOr(0, "closed", true));
            })
        .Bind(
            "from_data",
            [type](const Points& points, const Faces& faces, const Py::Arguments& args) {
                return type.Wrap(Build(points, faces, args));
            })
        .Bind(
            "copy",
            [type](const Polygon& source) {
                return Wrap(type, source->Duplicate(), "cannot copy an empty polygon mesh");
            })
        .Bind(
            "cube",
            [type](const Py::Arguments& args) {
                CheckArguments(args, {"width", "height", "depth"});
                const float width = Positive(args.GetOr(0, "width", 1.f));
                auto        mesh  = std::make_shared<Soup>();
                SoupShapes::Cube(
                    mesh.get(),
                    width,
                    Positive(args.GetOr(1, "height", width)),
                    Positive(args.GetOr(2, "depth", width)));
                return SolidSoup(type, std::move(mesh));
            })
        .Bind(
            "sphere",
            [type](const Py::Arguments& args) {
                CheckArguments(args, {"radius", "slices", "stacks"});
                const size_t slices = args.GetOr(1, "slices", 32u);
                const size_t stacks = args.GetOr(2, "stacks", 16u);
                CheckGrid(slices, stacks);
                auto mesh = std::make_shared<Soup>();
                SoupShapes::Sphere(
                    mesh.get(), Positive(args.GetOr(0, "radius", 1.f)), slices, stacks);
                return SolidSoup(type, std::move(mesh));
            })
        .Bind(
            "torus",
            [type](float major, float minor, unsigned slices, unsigned sides) {
                CheckGrid(slices, sides);
                if (sides < 3 || Positive(major) <= Positive(minor)) {
                    throw std::invalid_argument("torus requires a nonzero hole");
                }
                auto mesh = std::make_shared<Soup>();
                SoupShapes::Torus(mesh.get(), major, minor, slices, sides, 0, 360);
                return SolidSoup(type, std::move(mesh));
            })
        .Bind("translate", [type](const Polygon& source, const Point& delta) {
            const auto shift = Vector(delta);
            auto       mesh  = source->Duplicate();
            if (!mesh || !mesh->Check()) {
                throw std::invalid_argument("cannot translate missing geometry");
            }
            for (auto& p : mesh->Vertices().View()) {
                p += shift;
            }
            return SolidSoup(type, std::move(mesh));
        });

    /*
     * Both axial primitives take the same radius, height and radial resolution.
     */
    const auto axial = [type](auto build) {
        return [type, build](float radius, float height, const Py::Arguments& args) {
            CheckArguments(args, {"sides"});
            const auto sides = args.GetOr(0, "sides", 32u);
            CheckGrid(sides, 2);
            auto mesh = std::make_shared<Soup>();
            build(mesh.get(), sides, Positive(radius), Positive(height));
            return SolidSoup(type, std::move(mesh));
        };
    };
    module.Bind("cylinder", axial(&SoupShapes::Cylinder)).Bind("cone", axial(&SoupShapes::Cone));
}

}

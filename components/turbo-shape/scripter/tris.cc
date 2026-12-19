/**
 * @file tris.cc
 * @brief Exposes indexed triangle diagnostics, shape-preserving repair and certified quad layouts.
 */

#include "modules.h"

#include "soup/soup.h"
#include "tris/manifold.h"
#include "tris/tris-builder.h"
#include "tris/tris.h"

#ifdef TS_HAS_BVH
#include "tris/quad.h"
#endif

#include <optional>
#include <string>

namespace XOS::TS::Scripter::Detail {

namespace {

using Triangles = std::shared_ptr<Tris>;

/**
 * @brief Imports an indexed analysis mesh without silently dropping duplicate corners.
 * @param points Native positions copied into the triangle builder.
 * @param faces Triangles, potentially sharing a nonmanifold edge or vertex.
 * @return Indexed data for inspection or repair, without a solid guarantee.
 * @throws std::exception For an invalid triangle buffer.
 */
Triangles ReadTriangles(const Points& points, const Faces& faces) {
    const auto  count = CheckPolygons(points, faces);
    TrisBuilder builder;
    builder.PreallocVerticesMem(points.size());
    builder.PreallocIndicesMem(count);
    for (const auto& p : points) {
        builder.AddVertex(p[0], p[1], p[2]);
    }
    for (const auto& face : faces) {
        if (face.size() != 3 || face[0] == face[1] || face[1] == face[2] || face[2] == face[0]) {
            throw std::invalid_argument("expected three distinct indices per triangle");
        }
        builder.AddFace(face[0], face[1], face[2]);
    }
    return builder.Commit();
}

/**
 * @brief Reports original face, vertex and edge selections in a Python dictionary.
 * @param mesh Indexed analysis data.
 * @return Native manifold diagnostics, including both boundary policies.
 */
Py::Object Inspect(const Triangles& mesh) {
    const auto report = TrisManifold::Inspect(*mesh);
    auto       result = Py::Object::Dict();
    result.SetItem("manifold", report.IsManifold())
        .SetItem("closed", report.IsManifold(true))
        .SetItem("invalid_faces", report.invalid_faces_)
        .SetItem("isolated_vertices", report.isolated_vertices_)
        .SetItem("non_manifold_vertices", report.non_manifold_vertices_)
        .SetItem("non_manifold_edges", report.non_manifold_edges_)
        .SetItem("boundary_edges", report.boundary_edges_);
    return result;
}

#ifdef TS_HAS_BVH
/**
 * @brief Converts a triangle mesh and exposes diagnostics only for the exact requested settings.
 * @param type Registered polygon class.
 * @param mesh Source shared with the native converter for this call.
 * @param args Optional budget, feature settings, organic density, workspace and report switch.
 * @return Validated polygon mesh or a report containing that same mesh.
 * @throws std::exception For unsupported settings or a rejected result.
 */
Py::Object
Quadrangulate(const Py::Class<Soup>& type, const Triangles& mesh, const Py::Arguments& args) {
    CheckArguments(
        args,
        {"max_faces",
         "preserve_sharp",
         "max_deviation",
         "max_volume_error",
         "atlas_triangles",
         "preview",
         "report",
         "sharp_angle",
         "adaptive_scale",
         "preserve_triangles",
         "guides",
         "minimum_cost_flow",
         "simplify_singularities",
         "refine_shape"});
    QuadOptions options;
    options.max_faces_        = args.GetOr(0, "max_faces", options.max_faces_);
    options.preserve_sharp_   = args.GetOr(1, "preserve_sharp", options.preserve_sharp_);
    options.max_deviation_    = args.GetOr(2, "max_deviation", options.max_deviation_);
    options.max_volume_error_ = args.GetOr(3, "max_volume_error", options.max_volume_error_);
    options.atlas_triangles_  = args.GetOr(4, "atlas_triangles", options.atlas_triangles_);
    auto       preview = args.GetOr<std::optional<std::shared_ptr<QuadPreview>>>(5, "preview", {});
    const auto report  = args.GetOr(6, "report", false);
    options.sharp_angle_        = args.GetOr(7, "sharp_angle", options.sharp_angle_);
    options.adaptive_scale_     = args.GetOr(8, "adaptive_scale", options.adaptive_scale_);
    options.preserve_triangles_ = args.GetOr(9, "preserve_triangles", options.preserve_triangles_);
    options.guides_             = args.GetOr(10, "guides", options.guides_);
    options.minimum_cost_flow_  = args.GetOr(11, "minimum_cost_flow", options.minimum_cost_flow_);
    options.simplify_singularities_ =
        args.GetOr(12, "simplify_singularities", options.simplify_singularities_);
    options.refine_shape_ = args.GetOr(13, "refine_shape", options.refine_shape_);

    TrisQuad    converter(mesh);
    const auto  ok   = preview ? converter.Convert(options, **preview) : converter.Convert(options);
    const auto& info = converter.Report();
    if (!ok) {
        throw std::runtime_error(
            "quad conversion rejected with code " + std::to_string(static_cast<int>(info.status_)));
    }
    auto result = SolidSoup(type, converter.GetSoup());
    if (!report) {
        return result;
    }
    auto data = Py::Object::Dict();
    data.SetItem("mesh", result)
        .SetItem("automatic", info.automatic_)
        .SetItem("face_limit", info.face_limit_)
        .SetItem("faces", info.faces_)
        .SetItem("watertight", info.watertight_)
        .SetItem("irregular_vertices", info.irregular_vertices_)
        .SetItem("source_error", info.source_error_)
        .SetItem("result_error", info.result_error_)
        .SetItem("volume_error", info.volume_error_)
        .SetItem("edge_cv", info.edge_cv_)
        .SetItem("area_cv", info.area_cv_)
        .SetItem("min_jacobian", info.min_jacobian_)
        .SetItem("max_aspect", info.max_aspect_);
    return data;
}
#endif

}

/**
 * @brief Registers triangle analysis and independently checked output operations.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindTris(const Py::Object& module, Types& types) {
    types.tris_.Property<&Tris::VerticesCount>("vertex_count")
        .Property<&Tris::IndicesCount>("index_count")
        .Property<&Tris::Empty>("empty")
        .Method<&Tris::IsManifold>("is_manifold");
    const auto& type = types.tris_;
    module
        .Bind(
            "from_data",
            [type](const Points& points, const Faces& faces) {
                return type.Wrap(ReadTriangles(points, faces));
            })
        .Bind(
            "from_soup",
            [type](const Polygon& mesh) {
                return Wrap(type, Tris::MakeFromSoup(mesh.get()), "checked triangulation failed");
            })
        .Bind(
            "to_soup",
            [polygon = types.soup_](const Triangles& mesh) {
                return SolidSoup(polygon, mesh->ToSoup());
            })
        .Bind("indices", [](const Triangles& mesh) { return Py::Object::From(mesh->Indices()); })
        .Bind(
            "vertices",
            [](const Triangles& mesh) {
                Points points;
                points.reserve(mesh->VerticesCount());
                for (const auto& p : mesh->Vertices()) {
                    points.push_back({p.x, p.y, p.z});
                }
                return points;
            })
        .Bind<&Inspect>("inspect");

    /*
     * Splitting a pinched vertex can leave a geometric contact. Never
     * treat a purely combinatorial split as a certified solid repair.
     */
    const auto edit = [type](bool split) {
        return [type, split](const Triangles& input, const Py::Arguments& args) {
            CheckArguments(args, {"closed"});
            const bool closed  = args.GetOr(0, "closed", true);
            auto       result  = split ? TrisManifold::Split(*input, nullptr, closed)
                                       : TrisManifold::Repair(*input, nullptr, nullptr, closed);
            auto       polygon = result ? result->ToSoup() : nullptr;
            if (!polygon || !IsEmbedded(*polygon, closed)) {
                throw std::runtime_error("triangle repair left invalid geometry or contacts");
            }
            return type.Wrap(std::move(result));
        };
    };
    module.Bind("repair", edit(false)).Bind("split", edit(true));
#ifdef TS_HAS_BVH
    module.BindClass<QuadPreview>("QuadPreview").Method<&QuadPreview::Clear>("clear");
    module.Bind(
        "quadrangulate", [polygon = types.soup_](const Triangles& mesh, const Py::Arguments& args) {
            return Quadrangulate(polygon, mesh, args);
        });
#endif
}

}

/**
 * @file surface-doctor.cc
 * @brief Translates surface repair diagnostics to script selections with stable source indices.
 */

#include "modules.h"

#include "surface/doctor/doctor.h"

#if defined(TS_HAS_SOUP) && defined(TS_HAS_CONVERT)
#include "convert/soup.h"
#include "soup/soup.h"
#endif

#include <string>

namespace XOS::TS::Scripter::Detail {

namespace {
namespace Doctor = Surface::Doctor;

/**
 * @brief Preserves source handle numbers including gaps left by deleted elements.
 * @param handles Original diagnostic selection.
 * @return Live slot numbers in report order.
 */
template <class Handle>
std::vector<Surface::IndexType> Indices(const std::vector<Handle>& handles) {
    std::vector<Surface::IndexType> result;
    result.reserve(handles.size());
    for (auto handle : handles) {
        result.push_back(handle.Index());
    }
    return result;
}

/**
 * @brief Reads tolerances in model units, leaving unspecified options at native defaults.
 * @param args Options after the source mesh.
 * @return Parameters to validate in the native inspector.
 * @throws std::invalid_argument For unknown or repeated options.
 */
Doctor::Options Settings(const Py::Arguments& args) {
    CheckArguments(
        args,
        {"relative_tolerance",
         "minimum_length",
         "minimum_area",
         "stitch_distance",
         "max_hole_edges"});
    Doctor::Options settings;
    settings.relative_tolerance_ =
        args.GetOr(0, "relative_tolerance", settings.relative_tolerance_);
    settings.minimum_length_  = args.GetOr(1, "minimum_length", settings.minimum_length_);
    settings.minimum_area_    = args.GetOr(2, "minimum_area", settings.minimum_area_);
    settings.stitch_distance_ = args.GetOr(3, "stitch_distance", settings.stitch_distance_);
    settings.max_hole_edges_  = args.GetOr(4, "max_hole_edges", settings.max_hole_edges_);
    return settings;
}

/**
 * @brief Keeps each disconnected intersection group and its ordered pairs together.
 * @param mesh Source retained by the script.
 * @param args Optional inspector tolerances.
 * @return Dictionary distinguishing incomplete inspection from an empty selection.
 * @throws std::exception For invalid tolerances or conversion failure.
 */
Py::Object Inspect(const Mesh& mesh, const Py::Arguments& args) {
    const auto              report = Doctor::Inspect(*mesh, Settings(args));
    std::vector<Py::Object> groups;
    for (const auto& group : report.intersections_) {
        std::vector<std::array<Surface::IndexType, 2>> pairs;
        pairs.reserve(group.pairs_.size());
        for (const auto& pair : group.pairs_) {
            pairs.push_back({pair[0].Index(), pair[1].Index()});
        }
        auto item = Py::Object::Dict();
        item.SetItem("faces", Indices(group.faces_)).SetItem("pairs", pairs);
        groups.push_back(std::move(item));
    }
    auto result = Py::Object::Dict();
    result.SetItem("clean", report.IsClean())
        .SetItem("complete", report.complete_)
        .SetItem("manifold", report.manifold_)
        .SetItem("watertight", report.watertight_)
        .SetItem("open_halfedges", Indices(report.open_halfedges_))
        .SetItem("degenerate_edges", Indices(report.degenerate_edges_))
        .SetItem("degenerate_faces", Indices(report.degenerate_faces_))
        .SetItem("isolated_vertices", Indices(report.isolated_vertices_))
        .SetItem("invalid_vertices", Indices(report.invalid_vertices_))
        .SetItem("unresolved_faces", Indices(report.unresolved_faces_))
        .SetItem("reversed_faces", Indices(report.reversed_faces_))
        .SetItem("zero_volume_shells", Indices(report.zero_volume_shells_))
        .SetItem("intersections", groups);
    return result;
}

/**
 * @brief Repairs an unpublished surface and retains only a certified result.
 * @param type Registered halfedge mesh class.
 * @param result Private branch or temporary converted input.
 * @param args Native repair tolerances supplied by the caller.
 * @return Repaired, closed surface owned by the script.
 * @throws std::exception For invalid settings or a failed repair.
 */
Py::Object Repair(const Py::Class<Surface::Mesh>& type, Mesh result, const Py::Arguments& args) {
    Doctor::Report remaining;
    if (!Doctor::Repair(*result, Settings(args), &remaining) || !remaining.IsClean() ||
        result->IsEmpty()) {
        throw std::runtime_error(
            "surface repair failed with code " +
            std::to_string(static_cast<int>(remaining.repair_error_)));
    }
    return type.Wrap(std::move(result));
}

#if defined(TS_HAS_SOUP) && defined(TS_HAS_CONVERT)
/**
 * @brief Retains contacts for diagnosis without exposing them through a surface handle.
 * @param source Imported polygon data with intact face loops.
 * @return Private working mesh with the original face numbering.
 * @throws std::invalid_argument When the halfedge representation would lose data.
 */
Mesh DiagnosticMesh(const Polygon& source) {
    if (!source->Check() || !source->FacesCount() || source->LooseEdgesIndices().Count()) {
        throw std::invalid_argument("expected indexed polygon faces without loose edges");
    }

    /*
     * The legacy converter can skip unrepresentable faces. A selection on a
     * shortened mesh could point to unrelated faces in the imported model.
     */
    auto mesh = Convert::SoupConversion::ToMesh(source.get());
    if (!mesh || mesh->FacesCount() != source->FacesCount() ||
        mesh->VerticesCount() != source->VerticesCount()) {
        throw std::invalid_argument("diagnosis requires lossless halfedge conversion");
    }
    return mesh;
}
#endif

}

/**
 * @brief Registers a read-only inspector and an independent repaired result.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindSurfaceDoctor(const Py::Object& module, Types& types) {
    module.Bind<&Inspect>("inspect")
        .Bind("is_watertight", [](const Mesh& mesh) { return Doctor::IsWatertight(*mesh); })
        .Bind("repair", [type = types.mesh_](const Mesh& source, const Py::Arguments& args) {
            return Repair(type, source->MakeSnapshot(), args);
        });
#if defined(TS_HAS_SOUP) && defined(TS_HAS_CONVERT)
    module
        .Bind(
            "inspect_soup",
            [](const Polygon& source, const Py::Arguments& args) {
                return Inspect(DiagnosticMesh(source), args);
            })
        .Bind(
            "repair_soup", [type = types.mesh_](const Polygon& source, const Py::Arguments& args) {
                return Repair(type, DiagnosticMesh(source), args);
            });
#endif
}

}

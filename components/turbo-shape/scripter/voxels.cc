/**
 * @file voxels.cc
 * @brief Exposes native sparse volumes with independent edits and set operations.
 */

#include "modules.h"

#include "voxels/csg.h"
#include "voxels/voxels-builder.h"
#include "voxels/voxels.h"

#include <cmath>

namespace XOS::TS::Scripter::Detail {

/**
 * @brief Registers grid creation and edits that preserve the input distance field.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindVoxels(const Py::Object& module, Types& types) {
    using Grid = std::shared_ptr<Voxels>;
    types.grid_.Property<&Voxels::Empty>("empty");
    const auto& type = types.grid_;
    module
        .Bind(
            "from_data",
            [type](
                const Points&        points,
                const Faces&         faces,
                float                voxelSize,
                const Py::Arguments& args) {
                CheckArguments(args, {"band"});
                const auto band = Positive(args.GetOr(0, "band", 3.f));
                CheckPolygons(points, faces);
                VoxelsBuilder builder;
                builder.ReserveVertices(points.size());
                builder.ReserveFaces(faces.size());
                for (const auto& p : points) {
                    builder.AddVertex(p.data());
                }
                for (const auto& face : faces) {
                    builder.AddFace(face.data(), face.size());
                }
                auto grid = std::make_shared<Voxels>(builder.Build(Positive(voxelSize), band));
                if (grid->Empty()) {
                    throw std::runtime_error("empty voxel grid");
                }
                return type.Wrap(std::move(grid));
            })
        .Bind(
            "offset",
            [type](const Grid& source, float distance) {
                auto result = std::make_shared<Voxels>(source->DeepClone());
                if (!std::isfinite(distance) || !result->Offset(distance)) {
                    throw std::runtime_error("voxel offset failed");
                }
                return type.Wrap(std::move(result));
            })
        .Bind("smooth", [type](const Grid& source) {
            auto result = std::make_shared<Voxels>(source->DeepClone());
            if (!result->Laplacian()) {
                throw std::runtime_error("volume smoothing failed");
            }
            return type.Wrap(std::move(result));
        });
    const auto operation = [type](auto compute) {
        return [type, compute](const Grid& left, const Grid& right) {
            auto result = std::make_shared<Voxels>();
            if (!compute(left.get(), right.get(), result.get())) {
                throw std::runtime_error("voxel boolean requires compatible nonempty grids");
            }
            return type.Wrap(std::move(result));
        };
    };
    module.Bind("union", operation(&VoxelsCSGBoolean::Union))
        .Bind("intersection", operation(&VoxelsCSGBoolean::Intersection))
        .Bind("difference", operation(&VoxelsCSGBoolean::Difference));
}

}

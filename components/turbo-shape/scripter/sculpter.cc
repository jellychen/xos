/**
 * @file sculpter.cc
 * @brief Shares native sculpting sessions, preset brushes and persistent stroke history with
 * Python.
 */

#include "modules.h"

#include "sculpter/sculpter.h"
#include "surface/mesh.h"

#include <string>

namespace XOS::TS::Scripter::Detail {

namespace {

using Session = std::shared_ptr<Sculpter::Session>;

/**
 * @brief Dispatches an entire path through one native transaction and its final surface audit.
 * @param session Editor retaining the original surface and its history.
 * @param name Exact brush name from the native catalog.
 * @param path Model-space dab centers in stroke order.
 * @param radius Positive brush radius.
 * @param args Optional brush settings shared across the stroke.
 * @return True when a changed, verified surface was committed.
 * @throws std::exception For unrecognized settings, malformed samples or a missing brush.
 */
bool Stroke(
    const Session&       session,
    std::string_view     name,
    const Points&        path,
    double               radius,
    const Py::Arguments& args) {
    CheckArguments(
        args,
        {"strength",
         "normal",
         "drag",
         "pressure",
         "mirror",
         "origin",
         "detail",
         "spacing",
         "color",
         "face_set",
         "lock_boundary",
         "front_faces_only",
         "angle"});
    const auto* preset = Sculpter::FindPreset(name);
    if (!preset) {
        throw std::invalid_argument("unknown sculpting tool");
    }

    Sculpter::Brush brush(preset->tool_, radius);
    brush.strength_ = args.GetOr(0, "strength", brush.strength_);
    const auto axes = args.GetOr<std::array<bool, 3>>(4, "mirror", {});
    brush.mirror_   = {axes[0], axes[1], axes[2]};
    brush.origin_   = Vector(args.GetOr<Point>(5, "origin", {}));
    brush.detail_   = args.GetOr(6, "detail", brush.detail_);
    brush.color_ =
        Vector(args.GetOr<Point>(8, "color", {brush.color_.x, brush.color_.y, brush.color_.z}));
    brush.face_set_         = args.GetOr(9, "face_set", brush.face_set_);
    brush.lock_boundary_    = args.GetOr(10, "lock_boundary", brush.lock_boundary_);
    brush.front_faces_only_ = args.GetOr(11, "front_faces_only", brush.front_faces_only_);

    /*
     * Resolve all arguments before entering the stroke. A Python conversion
     * failure cannot leave an active stroke or a partially published mesh.
     */
    Sculpter::Sample sample;
    sample.normal_   = Vector(args.GetOr<Point>(1, "normal", {}));
    sample.drag_     = Vector(args.GetOr<Point>(2, "drag", {}));
    sample.pressure_ = args.GetOr(3, "pressure", sample.pressure_);
    sample.angle_    = args.GetOr(12, "angle", sample.angle_);
    std::vector<Sculpter::Sample> samples;
    samples.reserve(path.size());
    for (const auto& p : path) {
        sample.center_ = Vector(p);
        samples.push_back(sample);
    }
    return session->ApplyStroke(brush, samples, args.GetOr(7, "spacing", .25));
}

}

/**
 * @brief Registers the brush catalog, scoped stroke history and optional voxel remeshing.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindSculpter(const Py::Object& module, Types& types) {
    using Snapshot = Sculpter::Snapshot;
    auto snapshot  = module.BindClass<Snapshot>("Snapshot");
    snapshot.Property<&Snapshot::IsValid>("valid");
    auto session = module.BindClass<Sculpter::Session, Mesh>("Session");
    session.Method<&Sculpter::Session::Undo>("undo").Method<&Sculpter::Session::Redo>("redo");
#if defined(TS_HAS_VOXELS) && defined(TS_HAS_CONVERT) && defined(TS_HAS_BVH)
    session.Method<&Sculpter::Session::VoxelRemesh>("voxel_remesh");
#endif
    module
        .Bind(
            "presets",
            []() {
                std::vector<std::string> names;
                for (const auto& preset : Sculpter::Presets()) {
                    names.emplace_back(preset.name_);
                }
                return names;
            })
        .Bind<&Stroke>("stroke")
        .Bind(
            "snapshot",
            [snapshot](const Session& owner) {
                return snapshot.Wrap(std::make_shared<Snapshot>(owner->TakeSnapshot()));
            })
        .Bind(
            "rollback",
            [](const Session& owner, const std::shared_ptr<Snapshot>& state) {
                return owner->Rollback(*state);
            })
        .Bind("preview", [type = types.mesh_](const Session& owner) {
            return Wrap(type, owner->Preview(), "sculpting session is stale");
        });
}

}

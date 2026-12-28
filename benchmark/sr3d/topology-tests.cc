/**
 * @file topology-tests.cc
 * @brief Exercise the Sr3D native topology bridge with renderable control cages.
 */
#include "app/sr3d/model/topology.h"
#include "app/sr3d/model/sculpt.h"
#include "components/nerion/scene/geometry.h"
#include "app/sr3d/historical/items/document.h"
#include "app/sr3d/historical/history.h"
#include "app/sr3d/model/face-patch.h"
#include "components/turbo-shape/surface/operator/knife/face-plane.h"
#include "app/sr3d/model/pick-view.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
#include <iostream>
#include <glm/geometric.hpp>
#include <stdexcept>

using namespace XOS::Sr3d::Detail;

/**
 * @brief Check native subdivision and mirrored seam closure on an asymmetric box.
 * @return Zero on success.
 */
void CheckSculptSurfaces();
void CheckEditPicking();
void CheckMirror();

/**
 * @brief A pending switch must use the topology that just finished evaluating.
 * @param cage Original box or its committed subdivision.
 * @param points Expected vertex count.
 * @param edges Expected edge count.
 * @param faces Expected polygon count.
 */
void CheckDomainSwitch(const Cage& cage, size_t points, size_t edges, size_t faces) {
    const auto selected = SelectParts(cage, {.action_ = MeshAction::ALL, .domain_ = 0});
    const auto lines    = ConvertSelection(cage, 0, 1, selected);
    const auto polygons = ConvertSelection(cage, 0, 2, selected);
    if (selected.size() != points || lines.size() != edges || polygons.size() != faces ||
        ConvertSelection(cage, 1, 2, lines) != polygons ||
        ConvertSelection(cage, 2, 0, polygons) != selected) {
        throw std::runtime_error("Component selection lost during a domain switch");
    }
}

/** @brief Check fixed Layer3D rails and the blended junction through the editor bridge. */
void CheckEdgeProfile(const std::shared_ptr<const Cage>& cage, const PartIds& edges) {
    const auto cut = EvaluateMesh(cage, {.action_ = MeshAction::BEVEL, .domain_ = 1,
                                         .amount_ = 20, .segments_ = 4, .selected_ = edges});
    if (!cut || cut->cage_->points_.size() != 152 || cut->cage_->offsets_.size() != 151) {
        throw std::runtime_error("Layer3D bevel topology");
    }
    // The source is an asymmetric box. Measure inward from its positive corner.
    auto corner = cage->points_.front();
    for (auto p : cage->points_) {
        corner = glm::max(corner, p);
    }
    for (glm::vec3 distance : {glm::vec3{5, 20, 5}, glm::vec3{11.25f, 20, 1.25f},
                               glm::vec3{11.870882f, 2.293518f, 11.870882f}, glm::vec3(7.485726f)}) {
        const auto& points = cut->cage_->points_;
        if (std::none_of(points.begin(), points.end(), [&](auto p) {
                return glm::distance(corner - p, distance) < 1e-4f;
            })) {
            throw std::runtime_error("Layer3D bevel samples");
        }
    }
}

void CheckBevelHandles(const std::shared_ptr<const Cage>& cage) {
    glm::vec3 center{}, normal{};
    float limit = 0;
    if (!SelectionAxis(*cage, 0, {0}, center, normal, &limit) ||
        !(limit < 140 && limit > 139.9f)) {
        throw std::runtime_error("Vertex bevel handle limit");
    }
    auto preview = [&](float distance) {
        return EvaluateMesh(cage, {.action_ = MeshAction::BEVEL, .domain_ = 0,
                                   .amount_ = distance, .selected_ = {0}});
    };
    const auto exact = preview(limit), overshoot = preview(100000), back = preview(5);
    if (!exact || !overshoot || !back || exact->cage_->points_ != overshoot->cage_->points_ ||
        back->cage_->points_ == overshoot->cage_->points_) {
        throw std::runtime_error("Vertex bevel disappears or sticks at the limit");
    }
}

/** @brief Build a consistently wound cube with shared corners. */
Cage UnitCube() {
    Cage cube;
    for (int i = 0; i < 8; ++i) {
        cube.points_.emplace_back(i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : -1);
    }
    cube.offsets_ = {0, 4, 8, 12, 16, 20, 24};
    cube.corners_ = {0,2,3,1, 4,5,7,6, 0,1,5,4, 1,3,7,5, 3,2,6,7, 2,0,4,6};
    return cube;
}

/** @brief Shift splits adjacent caps and keeps the motion on each face normal. */
void CheckFaceOffsets() {
    // Skew the side rails: an axis-aligned cube conceals out-of-plane drift.
    auto cube = UnitCube();
    for (auto& p : cube.points_) {
        p.x += .35f * p.y - .17f * p.z;
    }
    const auto source = std::make_shared<const Cage>(std::move(cube));
    const MeshRequest invalid{.action_ = MeshAction::INSET, .domain_ = 2,
                              .amount_ = 0.f, .selected_ = {1, 2}};
    if (EvaluateMesh(source, invalid)) {
        throw std::runtime_error("Degenerate inset was published");
    }
    for (auto action : {MeshAction::EXTRUDE, MeshAction::INSET}) {
        MeshRequest request{.action_ = action, .domain_ = 2, .amount_ = .15f, .selected_ = {1, 2}};
        for (bool individual : {false, true, false}) {
            request.individual_ = individual;
            PartIds selected;
            const auto result = EvaluateMesh(source, request, {}, &selected);
            if (!result || selected.size() != 2 ||
                result->cage_->points_.size() != (individual ? 16 : 14) ||
                !EditSurface(*result->cage_)) {
                throw std::runtime_error("Adjacent face offset lost connectivity or selection");
            }
            if (!individual && action == MeshAction::INSET) {
                const auto& mesh = *result->cage_;
                for (auto id : selected) {
                    glm::vec3 center{}, normal{};
                    if (!SelectionAxis(*source, 2, {id}, center, normal)) {
                        throw std::runtime_error("Missing original plane");
                    }
                    for (auto i = mesh.offsets_[id]; i < mesh.offsets_[id + 1]; ++i) {
                        const auto delta = mesh.points_[mesh.corners_[i]] - center;
                        if (std::abs(glm::dot(delta, normal)) > 1.e-5f) {
                            throw std::runtime_error("Inset pulled the crease out of plane");
                        }
                    }
                }
            }
            if (!individual) {
                continue;
            }
            for (auto id : selected) {
                glm::vec3 center{}, normal{}, next{}, direction{};
                if (!SelectionAxis(*source, 2, {id}, center, normal) ||
                    !SelectionAxis(*result->cage_, 2, {id}, next, direction) ||
                    glm::dot(normal, direction) < .999f ||
                    glm::length(next - center - normal *
                        (action == MeshAction::EXTRUDE ? request.amount_ : 0.f)) > .001f) {
                    throw std::runtime_error("Individual cap moved off its own face axis");
                }
            }
        }
    }
}

/** @brief Compare front-only and through projections on a six-quad cube. */
void CheckKnife() {
    const auto cube = UnitCube();
    const auto patch = CopyFacePatch(cube, {0, 2});
    if (!patch || patch->points_.size() != 6 || patch->offsets_.size() != 3 ||
        CopyFacePatch(cube, {2, 2}) || CopyFacePatch(cube, {6})) {
        throw std::runtime_error("Face extraction changed connectivity");
    }
    Cage pinched = cube;
    pinched.corners_ = {0, 1, 2, 0, 3, 4};
    pinched.offsets_ = {0, 3, 6};
    pinched.points_.resize(5);
    if (EditSurface(pinched)) {
        throw std::runtime_error("Knife accepted disconnected fans at a shared vertex");
    }
    const auto mesh = EditSurface(cube);
    if (!mesh) {
        throw std::runtime_error("Missing knife test surface");
    }
    for (bool perspective : {false, true}) {
        XOS::TS::Surface::KnifeOps::Stroke cut;
        cut.viewport_ = {400, 400};
        cut.perspective_ = perspective;
        cut.local_to_clip_ = (perspective ? glm::frustumRH_NO(-.05,.05,-.05,.05,.1,100.)
                                          : glm::orthoRH_NO(-2.,2.,-2.,2.,.1,100.)) *
                             glm::translate(glm::dmat4(1), glm::dvec3(0, 0, -5));
        // Rotate a non-uniformly scaled cube. The hit plane, not the viewport,
        // determines the metric and the cursor must stay at vertex zero.
        const auto world = glm::scale(glm::rotate(glm::dmat4(1), .61, glm::dvec3(0, 1, 0)),
                                      glm::dvec3(1.2, .75, .6));
        const auto pixelAt = [&](glm::dvec3 worldPoint) {
            const auto p = cut.local_to_clip_ * glm::dvec4(worldPoint, 1);
            return glm::vec2(200 * (1 + p.x / p.w), 200 * (1 - p.y / p.w));
        };
        const auto center = glm::dvec3(world[3] + world[2]);
        PickView view(std::make_shared<PickMesh>(std::make_shared<Cage>(cube)), world,
                      cut.local_to_clip_, cut.viewport_, false);
        const auto hit = view.SurfaceHit(pixelAt(center));
        if (!hit || glm::distance(hit->position_, center) > 1.e-5 || view.SurfaceHit({1, 1})) {
            throw std::runtime_error("Face plane pick failed");
        }
        XOS::TS::Surface::KnifeOps::FacePlane plane{
            hit->position_, hit->normal_, cut.local_to_clip_, world, cut.viewport_};
        for (int sides : {3, 6, 48}) {
            for (const auto offset : {glm::dvec3(.21, .17, 0), glm::dvec3(-.14, .35, 0)}) {
                const auto rim = glm::dvec3(world * glm::dvec4(offset.x, offset.y, 1, 1));
                auto contour = plane.Contour(pixelAt(rim), sides);
                if (contour.surface_path_.size() != std::size_t(sides) ||
                    glm::distance(contour.points_.front(), pixelAt(rim)) > .001f) {
                    throw std::runtime_error("Face contour lost cursor orientation");
                }
                for (auto p : contour.surface_path_) {
                    const auto v = glm::dvec3(world * glm::dvec4(p, 1));
                    if (std::abs(p.z - 1) > 1.e-5 ||
                        std::abs(glm::distance(v, center) - glm::distance(rim, center)) > 1.e-5) {
                        throw std::runtime_error("Distorted face contour");
                    }
                }
                for (bool through : {false, true}) {
                    contour.through_ = through;
                    decltype(contour)::Edges selected;
                    if (!contour.Apply(*mesh, 6, &selected) ||
                        selected.size() != std::size_t(sides * (through ? 2 : 1))) {
                        throw std::runtime_error("Incorrect face plane cut or edge selection");
                    }
                }
            }
        }
        // Rounding a nearly aligned screen stroke used to split the rim halfway
        // between the landing point and the existing endpoint.
        XOS::TS::Surface::KnifeOps::Stroke::Edges strokes;
        auto along = cut;
        along.local_to_clip_ = glm::rotate(cut.local_to_clip_, .021, glm::dvec3(0, 0, 1));
        const auto pixel = [&](double x, double y) {
            const auto p = along.local_to_clip_ * glm::dvec4(x, y, 1, 1);
            return glm::vec2(200 * (1 + p.x / p.w), 200 * (1 - p.y / p.w));
        };
        const auto start = pixel(-1, -.2f);
        const auto landing = pixel(1, .13f);
        along.points_ = {start, landing};
        const auto first = along.Apply(*mesh, 6);
        const auto baseline = first ? SculptCage(*first) : nullptr;
        if (!baseline || baseline->points_.size() != 10) {
            throw std::runtime_error("Missing knife landing point");
        }
        for (int end : {-1, 1}) {
            along.points_ = {start, landing, pixel(1, end)};
            const auto result = along.Apply(*mesh, 6, &strokes);
            if (strokes.size() != 1 || strokes[0][0] < 8 || strokes[0][1] < 8) {
                throw std::runtime_error("Selected a split perimeter edge");
            }
            const auto cage = result ? SculptCage(*result) : nullptr;
            if (!cage || cage->points_ != baseline->points_ ||
                cage->corners_ != baseline->corners_ || cage->offsets_ != baseline->offsets_) {
                throw std::runtime_error("Following a rim changed the cut");
            }
        }
        cut.points_ = {{30,173}, {370,173}};
        for (bool through : {false, true}) {
            cut.through_ = through;
            const auto result = cut.Apply(*mesh, 6, &strokes);
            if (strokes.size() != (through ? 4 : 1)) {
                throw std::runtime_error("Incorrect number of selected cut edges");
            }
            const auto cage = result ? SculptCage(*result) : nullptr;
            if (!cage || cage->points_.size() != (through ? 12 : 10) ||
                cage->offsets_.size() != (through ? 11 : 8)) {
                throw std::runtime_error("Knife cut the wrong face layer");
            }
        }
        cut.through_ = false;
        cut.points_ = {{160,160}, {240,160}, {200,240}, {160,160}};
        const auto loop = cut.Apply(*mesh, 6, &strokes);
        if (!loop || !SculptCage(*loop) || strokes.size() != 3) {
            throw std::runtime_error("Closed knife path failed");
        }
        for (int sides : {3, 6, 32, 48, 128}) {
            cut.points_ = cut.Outline({200, 200}, {260, 200}, sides);
            if (cut.points_.size() != std::size_t(sides + 1) ||
                cut.points_.front() != cut.points_.back() || !cut.Apply(*mesh, 6, &strokes) ||
                strokes.size() != std::size_t(sides)) {
                throw std::runtime_error("Regular contour rejected");
            }
        }
        if (!cut.Outline({0,0}, {1,0}, 6).empty() ||
            !cut.Outline({0,0}, {60,0}, 2).empty() ||
            glm::distance(cut.Snap({101,99}, {-1,1,1}, {-1,1,1}, 10), glm::vec2(100,100)) > .01f ||
            glm::distance(cut.Snap({178,98}, {-1,1,1}, {1,1,1}, 10), glm::vec2(178,100)) > .01f) {
            throw std::runtime_error("Knife snap or minimum radius");
        }
        cut.points_ = {{5,5}, {18,12}};
        if (cut.Apply(*mesh, 6, &strokes) || !strokes.empty() || cut.Apply(*mesh, 5)) {
            throw std::runtime_error("Knife miss changed geometry");
        }
    }
}

int main() {
    CheckFaceOffsets();
    CheckKnife();
    CheckMirror();
    CheckEditPicking();
    CheckSculptSurfaces();
    auto box  = MakePrimitive(DefaultPrimitive(0, 160));
    auto cage = std::make_shared<Cage>();
    for (const auto& v : box.geometry_->Vertices()) {
        auto p = v.position_;
        cage->points_.emplace_back(p.x_ > 0 ? 60 : -80, p.y_, p.z_);
    }
    ReadPolygons(*cage, *box.source_);
    if (cage->offsets_.size() != 7) {
        throw std::runtime_error("Box lost its quad cage");
    }
    auto mirror = EvaluateMesh(cage, {.action_ = MeshAction::MIRROR});
    if (!mirror || mirror->size_[0] != 120) {
        throw std::runtime_error("Mirror sign or seam");
    }
    for (int i = 1; i <= 3; ++i) {
        auto preview = EvaluateMesh(cage, {.level_ = i});
        if (!preview || !preview->control_ || preview->control_->Indices().size() != 36 ||
            preview->cage_ != cage ||
            preview->display_->Indices().size() != 36u * (1u << (2 * i))) {
            throw std::runtime_error("Subdivision preview");
        }
    }
    auto baked = EvaluateMesh(cage, {.action_ = MeshAction::APPLY, .level_ = 1});
    if (!baked || baked->control_ || baked->level_ || baked->cage_->offsets_.size() != 25) {
        throw std::runtime_error("Apply");
    }
    CheckDomainSwitch(*cage, 8, 12, 6);
    CheckDomainSwitch(*baked->cage_, 26, 48, 24);
    // A rejected mesh must report failure even before it has a document version.
    auto invalid              = std::make_shared<Cage>(*cage);
    invalid->corners_.front() = static_cast<std::uint32_t>(invalid->points_.size());
    try {
        static_cast<void>(Sculpt(invalid, {}, {}, {}, {}, {}));
        throw std::runtime_error("Invalid sculpt input silently ignored");
    } catch (const std::invalid_argument&) {
        // The document worker translates this into a non-destructive error.
    }
    const auto stroke = [&](SculptSettings options) {
        return Sculpt(
            baked->cage_,
            baked,
            options,
            [pending = true]() mutable -> std::optional<SculptRay> {
                if (!pending) {
                    return {};
                }
                pending = false;
                return SculptRay{
                    {32, 0, 300},
                    { 0, 0,  -1},
                    {34, 0,   0}
                };
            },
            {},
            {});
    };
    const auto stamp = stroke({.symmetry_ = 1});
    if (!stamp || stamp == baked || !stamp->sculpt_) {
        throw std::runtime_error("Sculpt draw");
    }
    bool left = false, right = false;
    for (std::size_t i = 0; i < stamp->cage_->points_.size(); ++i) {
        const auto p = stamp->cage_->points_[i];
        if (p != baked->cage_->points_[i]) {
            left |= p.x < 0;
            right |= p.x > 0;
        }
    }
    if (!left || !right) {
        throw std::runtime_error("Symmetric dab");
    }
    const auto density = stroke({.adaptive_ = true});
    if (!density || density->cage_->points_.size() <= baked->cage_->points_.size()) {
        throw std::runtime_error("Dynamic topology");
    }
    const auto voxels = stroke({.voxel_ = 8});
    if (!voxels || !voxels->sculpt_ ||
        voxels->cage_->points_.size() == baked->cage_->points_.size()) {
        throw std::runtime_error("Voxel remesh");
    }
    auto extrude = EvaluateMesh(
        cage, {.action_ = MeshAction::EXTRUDE, .domain_ = 2, .amount_ = 10, .selected_ = {2}});
    if (!extrude || extrude->cage_->offsets_.size() != 11) {
        throw std::runtime_error("Extrude");
    }
    const auto edges = SelectParts(*cage, {.action_ = MeshAction::ALL, .domain_ = 1});
    if (edges.size() != 12) {
        throw std::runtime_error("Unexpected box edge count");
    }
    // After each model operation every selected id must exist in the resulting domain.
    const auto check = [&](const MeshRequest& request, int expected) {
        PartIds ids;
        auto    result = EvaluateMesh(cage, request, {}, &ids);
        if (!result || ids.empty() || (expected >= 0 && ids.size() != expected)) {
            throw std::runtime_error(
                "Selection transfer " + std::to_string(static_cast<int>(request.action_)) +
                " count " + std::to_string(ids.size()));
        }
        const auto all =
            SelectParts(*result->cage_, {.action_ = MeshAction::ALL, .domain_ = request.domain_});
        for (auto id : ids) {
            if (!std::binary_search(all.begin(), all.end(), id)) {
                throw std::runtime_error("Nonexistent element selected");
            }
        }
        return ids;
    };
    CheckEdgeProfile(cage, edges);
    CheckBevelHandles(cage);
    const auto first = edges.front();
    check({.action_ = MeshAction::BEVEL, .domain_ = 0, .amount_ = 3, .selected_ = {0}}, 3);
    check(
        {
            .action_   = MeshAction::MERGE,
            .domain_   = 0,
            .selected_ = {first >> 32, static_cast<unsigned>(first)}
    },
        1);
    check(
        {.action_   = MeshAction::BEVEL,
         .domain_   = 1,
         .amount_   = 3,
         .segments_ = 1,
         .selected_ = {first}},
        2);
    check(
        {.action_   = MeshAction::BEVEL,
         .domain_   = 1,
         .amount_   = 3,
         .segments_ = 4,
         .selected_ = {first}},
        5);
    check({.action_ = MeshAction::SPLIT, .domain_ = 1, .selected_ = {first}}, 2);
    check({.action_ = MeshAction::APPLY, .domain_ = 1, .level_ = 2, .selected_ = {first}}, 4);
    check({.action_ = MeshAction::APPLY, .domain_ = 2, .level_ = 2, .selected_ = {1}}, 16);
    check({.action_ = MeshAction::TRIANGULATE, .domain_ = 2, .selected_ = {1}}, 2);
    check({.action_ = MeshAction::SPLIT, .domain_ = 2, .selected_ = {1}}, 4);
    for (unsigned id = 0; id < 6; ++id) {
        glm::vec3 center{}, normal{};
        if (!SelectionAxis(*cage, 2, {id}, center, normal)) {
            throw std::runtime_error("Face frame");
        }
        for (auto action : {MeshAction::EXTRUDE, MeshAction::INSET}) {
            PartIds selected;
            auto    result = EvaluateMesh(
                cage,
                {.action_ = action, .domain_ = 2, .amount_ = 7, .level_ = 1, .selected_ = {id}},
                {},
                &selected);
            glm::vec3 next{}, direction{};
            if (!result || selected.size() != 1 ||
                !SelectionAxis(*result->cage_, 2, selected, next, direction) ||
                glm::length(next - center - normal * (action == MeshAction::EXTRUDE ? 7.f : 0.f)) >
                    .001f ||
                glm::dot(direction, normal) < .999f) {
                throw std::runtime_error("Cap or inset moved off the intended axis");
            }
        }
    }
    auto cut = EvaluateMesh(
        cage, {.action_ = MeshAction::RING_CUT, .domain_ = 1, .selected_ = {edges.front()}});
    if (!cut || cut->cage_->points_.size() != 12) {
        throw std::runtime_error("Midpoint loop cut");
    }
    for (const auto edge : edges) {
        for (const int count : {1, 3, 16}) {
            PartIds cuts;
            auto    split = EvaluateMesh(
                cage,
                {.action_       = MeshAction::RING_CUT,
                    .domain_       = 1,
                    .segments_     = count,
                    .cut_position_ = .27f,
                    .selected_     = {edge}},
                {},
                &cuts);
            if (!split || cuts.size() != 4u * count || !std::is_sorted(cuts.begin(), cuts.end())) {
                throw std::runtime_error("Loop count or selection");
            }
            const auto a = cage->points_[edge >> 32],
                       b = cage->points_[static_cast<unsigned>(edge)];
            for (int j = 0; j < count; ++j) {
                const float t = count == 1 ? .27f : float(j + 1) / (count + 1);
                for (int k = 0; k < 4; ++k) {
                    const auto p = split->cage_->points_[8 + 4 * j + k];
                    if (std::abs(glm::dot(p - a, b - a) / glm::dot(b - a, b - a) - t) > .0001f) {
                        throw std::runtime_error("Loop cut preview position");
                    }
                }
            }
            auto loop = SelectParts(
                *split->cage_,
                {.action_ = MeshAction::LOOP, .domain_ = 1, .selected_ = {cuts.front()}});
            if (loop.size() != 4) {
                throw std::runtime_error("Edge loop selection");
            }
        }
    }
    const auto ring = SelectParts(
        *cage, {.action_ = MeshAction::RING, .domain_ = 1, .selected_ = {edges.front()}});
    if (ring.size() != 4) {
        throw std::runtime_error("Ring traversal");
    }
    auto neighbors =
        SelectParts(*cage, {.action_ = MeshAction::GROW, .domain_ = 2, .selected_ = {0}});
    if (neighbors.size() != 5) {
        throw std::runtime_error("Grow by one step");
    }
    auto opposite =
        SelectParts(*cage, {.action_ = MeshAction::INVERT, .domain_ = 2, .selected_ = neighbors});
    if (opposite.size() != 1) {
        throw std::runtime_error("Inverse selection");
    }
    auto live = EvaluateMesh(
        cage,
        {.action_   = MeshAction::EXTRUDE,
         .domain_   = 2,
         .amount_   = 10,
         .level_    = 2,
         .selected_ = {2}});
    if (!live || live->level_ != 2 || live->cage_->offsets_.size() != 11 ||
        live->display_->Indices().size() != 960) {
        throw std::runtime_error("Live surface did not follow edited cage");
    }
    State before;
    before.mode_                = Mode::EDIT;
    before.selection_           = 2;
    before.parts_               = {2};
    before.objects_[0].version_ = mirror;
    auto after                  = before;
    after.parts_.clear();
    after.objects_[0].version_ = live;
    History<DocumentItem> history;
    history.Push(DocumentItem(before, after, {}));
    const auto undo = history.Step(false)->Restore(after, false);
    if (undo != before || history.Step(true)->Restore(undo, true) != after) {
        throw std::runtime_error("Topology history lost version or selection");
    }
    std::stop_source source;
    source.request_stop();
    if (EvaluateMesh(cage, {.level_ = 2}, source.get_token())) {
        throw std::runtime_error("Canceled operation committed");
    }
    for (int kind = 0; kind < 8; ++kind) {
        const auto shape = MakePrimitive(DefaultPrimitive(kind, 160));
        auto       seed  = std::make_shared<Cage>();
        for (const auto& v : shape.geometry_->Vertices()) {
            const auto p = v.position_;
            seed->points_.emplace_back(p.x_, p.y_, p.z_);
        }
        ReadPolygons(*seed, *shape.source_);
        if (!EvaluateMesh(seed, {.level_ = 1})) {
            throw std::runtime_error("Cannot subdivide primitive " + std::to_string(kind));
        }
    }
    std::cout << "Topology checks passed\n";
}

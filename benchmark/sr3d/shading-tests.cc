/**
 * @file shading-tests.cc
 * @brief Exercise object shading independently of the window system, with optional GPU captures.
 */

#include "app/sr3d/components/act/aio/m.h"
#include "app/sr3d/components/module/dashboard/face-tint.h"
#include "app/sr3d/components/module/dashboard/shading-queue.h"
#include "app/sr3d/components/module/surface/construction-grid.h"
#include "components/nerion/adapter/pass/coordinate-pass.h"
#include "components/nerion/scene/object-transform.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include "app/sr3d/historical/items/document.h"
#include "app/sr3d/model/normal-fans.h"
#include "app/sr3d/model/project-part.h"
#include "app/sr3d/model/tile-layout.h"
#include "app/sr3d/model/topology.h"
#include "common/thread/run-loop.h"
#include "components/nerion/isolated.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/camera/perspective.h"
#include "components/nerion/scene/material/inspect.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/scene.h"

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Sr3d::Detail;
using namespace XOS::Nerion;
using Clock = std::chrono::steady_clock;

/** @brief Preserve checks under release optimization. */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/** @brief Check real Nerion pass inputs, including off-origin CAD data and a distant pan. */
void TestConstructionGrid() {
    using XOS::Nerion::Detail::CoordinatePass;
    using XOS::Nerion::Detail::LocalTransform;
    Coordinate floor;
    ConfigureGrid(floor);
    const glm::dvec3 center{1.e9, -2.e9, 3.e9};
    for (auto source :
         {PlaneSource::XY,
          PlaneSource::YZ,
          PlaneSource::XZ,
          PlaneSource::SELECTION,
          PlaneSource::CAMERA}) {
        auto frame = PrincipalPlane(source, center);
        if (source == PlaneSource::SELECTION || source == PlaneSource::CAMERA) {
            frame = *OrientedPlane(center + glm::dvec3(1.5, 2., -3.), {1, 1, 0}, {0, 1, 1});
        }
        Workplane  work{source, frame, -5.25};
        Coordinate grid;
        ConfigureWorkplaneGrid(grid, work, center);
        Require(
            grid.cover_view_ && grid.xy_ && !grid.xz_ && !grid.yz_ &&
                grid.layers_.mask_ == floor.layers_.mask_ &&
                grid.grid_width_ == floor.grid_width_ && grid.grid_color_ == floor.grid_color_ &&
                grid.grid_alpha_ == floor.grid_alpha_ && grid.axis_alpha_ == floor.axis_alpha_,
            "workplane style diverged from object floor");
        Require(
            grid.x_color_ == (source == PlaneSource::YZ ? floor.y_color_ : floor.x_color_) &&
                grid.y_color_ == (source == PlaneSource::XY || source == PlaneSource::CAMERA ||
                                          source == PlaneSource::SELECTION
                                      ? floor.y_color_
                                      : floor.z_color_),
            "workplane axis colors");
        const auto expected = work.OffsetFrame().origin_ - center + frame.u_ * 4. - frame.v_ * 7.;
        auto       p        = LocalTransform(grid) * glm::vec4(4, -7, 0, 1);
        Require(
            glm::distance(glm::dvec3(p), expected) < 1.e-5,
            "grid out of register with drawing plane");
    }
    const auto view     = glm::translate(glm::mat4(1.f), glm::vec3(-84000, 76300, -50000));
    const auto parallel = glm::orthoRH_ZO(-40000.f, 40000.f, -30000.f, 30000.f, 1.f, 100000.f);
    const auto pinhole  = glm::perspectiveRH_ZO(glm::radians(70.f), 1.5f, 1.f, 100000.f);
    for (const auto& lens : {parallel, pinhole}) {
        auto pass = CoordinatePass::Prepare(floor, view, lens, 800, 2, 1);
        Require(
            pass && pass->controls_[11] >= 199999 && pass->controls_[16] == 84000 &&
                pass->controls_[17] == -76300 && pass->controls_[18] > 0 &&
                pass->controls_[22] == 0 && pass->controls_[26] == 0,
            "grid disappeared outside original bounds");
        auto closer = lens;
        closer[0].x *= 100;
        closer[1].y *= 100;
        auto zoom = CoordinatePass::Prepare(floor, view, closer, 800, 2, 1);
        Require(
            zoom && zoom->controls_[18] < pass->controls_[18] &&
                zoom->controls_[16] == pass->controls_[16] &&
                zoom->controls_[17] == pass->controls_[17],
            "zoom changed grid origin or failed to adapt spacing");
    }
    Coordinate finite;
    auto       original = CoordinatePass::Prepare(finite, view, parallel, 800, 2, 1);
    Require(
        original && original->controls_[11] == Coordinate::default_distance_,
        "non-editor grid changed radius");
}

/** @brief Build a 30-degree fold. Its second triangle has three times the area of the first. */
NormalFans::Geometry Fold(std::vector<uint32_t> indices = {0, 1, 2, 1, 0, 3}) {
    std::vector<Vertex> vertices(5);
    vertices[1].position_ = {1, 0, 0};
    vertices[2].position_ = {0, 1, 0};
    vertices[3].position_ = {0, -2.59807621f, 1.5f};
    vertices[4].position_ = {0, 0, -1};
    std::vector<Color> colors;
    for (size_t i = 0; i < vertices.size(); ++i) {
        vertices[i].uv_.x_ = float(i);
        colors.push_back({.1f * float(i), 0, 0, 1});
    }
    auto result = std::make_shared<Geometry>(
        std::move(vertices),
        std::move(indices),
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{},
        std::move(colors));
    result->AddGroup(0, 3, 0);
    result->AddGroup(3, 3, 1);
    return result;
}

/** @brief Validate inclusion at the threshold, fan weights and vertex attributes. */
void TestFold() {
    const auto source = Fold();
    NormalFans fans({source});
    Require(fans.Evaluate(-1).front() == source, "Flat input was duplicated");
    const auto hard = fans.Evaluate(299).front();
    Require(
        hard->Vertices().size() == 6 && hard->Indices()[0] != hard->Indices()[4],
        "Hard edge not split");
    Require(hard == fans.Evaluate(1).front(), "Unchanged interval reallocated");
    const auto soft = fans.Evaluate(300).front();
    Require(
        soft->Vertices().size() == 4 && soft->Indices()[0] == soft->Indices()[4],
        "Inclusive angle failed");
    const auto n = soft->Vertices()[soft->Indices()[0]].normal_;
    Require(
        std::abs(n.y_ - .258819f) < .00001f && std::abs(n.z_ - .965926f) < .00001f,
        "Corner normals were not angle weighted");
    Require(
        hard->Groups().size() == 2 && hard->Groups()[1].material_index_ == 1,
        "Lost material group");
    for (size_t i = 0; i < 6; ++i) {
        const auto from = source->Indices()[i], to = hard->Indices()[i];
        Require(
            hard->Vertices()[to].uv_.x_ == float(from) &&
                hard->Colors()[to].r_ == source->Colors()[from].r_,
            "UV or color changed");
    }
    Require(
        source->Vertices().size() == 5 && source->Vertices()[0].normal_.z_ == 0, "Source mutated");
    const auto flat = NormalFans({soft}).Evaluate(-1).front();
    Require(flat->Vertices()[0].normal_.z_ == 0, "Authored smooth normal survived flat shading");
    const auto soup   = source->ToNonIndexed();
    const auto welded = NormalFans({soup}).Evaluate(301).front();
    Require(
        welded->Indices().empty() && std::abs(welded->Vertices()[0].normal_.y_ - n.y_) < 1.e-5f,
        "Non-indexed soup seam");
    for (auto input :
         {Fold({0, 1, 2, 0, 1, 3}),
          Fold({0, 1, 2, 1, 0, 3, 0, 1, 4}),
          Fold({0, 1, 2, 0, 3, 4}),
          Fold({0, 1, 2, 1, 0, 0})}) {
        auto view = NormalFans({input}).Evaluate(1800).front();
        Require(
            view->Vertices().size() == input->Indices().size(),
            "Joined disjoint, flipped or invalid fans");
        for (const auto& v : view->Vertices()) {
            Require(std::isfinite(v.normal_.z_), "Nonfinite normal");
        }
    }
    std::stop_source cancel;
    cancel.request_stop();
    Require(fans.Evaluate(60, cancel.get_token()).empty(), "Cancelled display published");
}

/** @brief Share the same local normal across an artificial split between two sculpt tiles. */
void TestTiles() {
    const auto source = Fold();
    auto       layout = std::make_shared<TileLayout>();
    layout->index_.sources_  = {
        {0, 1, 2},
        {},
        {1, 0, 3}
    };
    layout->index_.indices_ = {
        {0, 1, 2},
        {},
        {0, 1, 2}
    };
    NormalFans::Pieces pieces;
    for (const auto& ids : layout->index_.sources_) {
        if (ids.empty()) {
            continue;
        }
        std::vector<Vertex> vertices;
        for (auto id : ids) {
            vertices.push_back(source->Vertices()[id]);
        }
        pieces.push_back(
            std::make_shared<Geometry>(std::move(vertices), std::vector<uint32_t>{0, 1, 2}));
    }
    NormalFans fans(std::move(pieces), layout);
    const auto split = fans.Evaluate(300);
    const auto a     = split[0]->Vertices()[0].normal_;
    const auto b     = split[1]->Vertices()[1].normal_;
    Require(a.y_ == b.y_ && a.y_ > .25f && a.y_ < .26f, "Tile seam remained visible");
}

/** @brief Check parametric shapes and a complete project round trip without changing the print
 * mesh. */
void TestModel() {
    const auto box = MakePrimitive(DefaultPrimitive(0, 10));
    NormalFans fans({box.geometry_});
    Require(fans.Evaluate(300).front()->Vertices().size() == 24, "Cube must have six flat sides");
    const auto sphere = fans.Evaluate(900).front();
    Require(sphere->Vertices().size() == 8, "Cube did not smooth at 90 degrees");
    for (const auto& v : sphere->Vertices()) {
        const auto n = v.normal_;
        Require(
            std::abs(std::abs(n.x_) - .5773503f) < .0001f &&
                std::abs(std::abs(n.z_) - .5773503f) < .0001f,
            "Tessellation biased cube shading");
    }
    const auto cylinder = MakePrimitive(Primitive{
        1, {5, 10, 24}
    });
    NormalFans sides({cylinder.geometry_});
    const auto shaft = sides.Evaluate(300).front();
    bool       cap = false, wall = false;
    for (const auto& v : shaft->Vertices()) {
        const auto n = v.normal_;
        if (std::abs(n.z_) > .999f) {
            cap = true;
        } else {
            Require(
                std::abs(n.z_) < .0001f && (v.position_.x_ * n.x_ + v.position_.y_ * n.y_) > 4.99f,
                "Cylinder cap bled into side");
            wall = true;
        }
    }
    Require(cap && wall, "Missing side or cap");
    auto cage = std::make_shared<Cage>();
    for (const auto& vertex : box.geometry_->Vertices()) {
        const auto p = vertex.position_;
        cage->points_.emplace_back(p.x_, p.y_, p.z_);
    }
    ReadPolygons(*cage, *box.source_);
    ProjectPart part{.cage_ = cage};
    const auto  file =
        std::filesystem::temp_directory_path() /
        ("sr3d-shading-" + std::to_string(Clock::now().time_since_epoch().count()) + ".sr3d");
    const auto cleanup = XOS::Common::ScopeExit([&]() noexcept {
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
    });
    Require(SaveProject({part}, file), "Cannot save legacy flat object");
    const auto old = LoadProject(file);
    Require(
        old && old->front().shading_ == SurfaceShading{}, "Legacy project needs a flat default");
    part.shading_  = {true, 387};
    auto other     = part;
    other.shading_ = {false, 1234};
    Require(SaveProject({part, other}, file), "Cannot save shading");
    const auto reopened = LoadProject(file);
    Require(
        reopened && reopened->size() == 2 && reopened->front().shading_ == part.shading_ &&
            reopened->back().shading_ == other.shading_ &&
            reopened->front().cage_->corners_ == cage->corners_ &&
            reopened->front().cage_->points_.size() == 8,
        "Shading round trip changed topology");
    part.shading_.angle_ = 1801;
    Require(
        !SaveProject({part}, file) && LoadProject(file)->size() == 2,
        "Invalid threshold replaced file");
}

/** @brief Mode and angle live on their own objects and undo as a whole batch. */
void TestHistory() {
    AioModel model;
    State    state = model.Get();
    state.objects_.resize(3);
    state.active_           = 0;
    state.selected_objects_ = {0, 2};
    model.Restore(state);
    model.Apply(Command::SHADE_MODE, 1);
    const auto before = model.Get();
    model.Apply(Command::SHADE_ANGLE, 413);
    const auto         after = model.Get();
    const DocumentItem item(before, after, {});
    const auto         undone = item.Restore(after, false);
    const auto         redone = item.Restore(undone, true);
    Require(
        undone.objects_[0].shading_.Key() == 300 && redone.objects_[2].shading_.Key() == 413 &&
            redone.objects_[1].shading_.Key() == -1,
        "Selection history");
    model.Apply(Command::SHADE_MODE, 0);
    model.Apply(Command::SHADE_MODE, 1);
    Require(model.Get().objects_[0].shading_.Key() == 413, "Flat toggle forgot the angle");
    state.objects_[2].locked_ = true;
    model.Restore(state);
    model.Apply(Command::SHADE_MODE, 1);
    Require(model.Get().objects_[0].shading_.Key() == -1, "Partially edited locked selection");
}

/** @brief A fast pointer cannot starve a slow preview or overwrite a later gesture. */
void TestDrag() {
    auto          mesh = std::make_shared<Mesh>(Fold());
    ShadedSurface display(mesh, nullptr);
    display.RetainCache(true);
    auto plan = display.Request(300);
    Require(display.Present(300, plan->Evaluate(300)), "Missing committed surface");
    Require(display.Request(250, true) == plan, "Preview dropped the adjacency");
    const auto gesture = display.Gesture();
    const auto first   = plan->Evaluate(250);
    Require(display.Request(310, true) == plan, "Next preview dropped the adjacency");
    Require(display.Present(250, first, gesture), "Continuous drag starved preview");
    Require(!display.Request(310) && !display.Gesture(), "Commit did not end preview");
    Require(!display.Present(260, first, gesture), "Late sample replaced commit");
    Require(display.Present(310, plan->Evaluate(310), gesture), "Lost committed angle");
    Require(
        display.Request(280, true) == plan && display.Gesture() != gesture, "Missing new gesture");
    Require(!display.Present(250, first, gesture), "Leaked between gestures");
    Require(!display.Request(310), "Rollback recomputed the unchanged display");
    Require(!display.Present(280, first, gesture + 1), "Late sample replaced rollback");
}

/** @brief Check latest-result delivery, original-buffer access and cancellation across removal. */
void TestQueue() {
    XOS::Common::RunLoop loop(32);
    auto                 bus    = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    auto                 source = Fold();
    auto                 mesh   = std::make_shared<Mesh>(source);
    auto                 target = std::make_shared<ShadedSurface>(mesh, nullptr);
    ShadingQueue         queue;
    int                  displayed = -1;
    auto subscription              = bus->Subscribe<ShadingReady>([&](const ShadingReady& ready) {
        if (auto owner = ready.target_.lock();
            owner && owner->Present(ready.angle_, ready.result_, ready.gesture_)) {
            displayed = ready.angle_;
        }
    });
    for (int value = 0; value <= 301; ++value) {
        queue.Submit(target, target->Request(value), bus);
    }
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (displayed < 0 && Clock::now() < deadline) {
        loop.RunUntilIdle();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(
        displayed == 301 && target->Source(*mesh) == source.get() &&
            mesh->GetGeometry()->Vertices().size() == 4,
        "Stale result or source change");
    queue.Submit(target, target->Request(1), bus);
    target.reset();
    loop.RunUntilIdle();
    Require(mesh->GetGeometry() == source, "Obsolete result replaced the restored mesh");
}

/** @brief Time the cold evaluation and equivalent angle changes on a million-triangle grid. */
void Dense() {
    constexpr uint32_t    w = 1024, h = 512;
    std::vector<Vertex>   vertices((w + 1) * (h + 1));
    std::vector<uint32_t> indices;
    indices.reserve(w * h * 6);
    for (uint32_t y = 0; y <= h; ++y) {
        for (uint32_t x = 0; x <= w; ++x) {
            const auto a          = y * (w + 1) + x;
            vertices[a].position_ = {float(x), float(y), float(x % 2) * .5f};
            if (x < w && y < h) {
                const auto b = a + w + 1;
                indices.insert(indices.end(), {a, a + 1, b, b, a + 1, b + 1});
            }
        }
    }
    auto       source = std::make_shared<Geometry>(std::move(vertices), std::move(indices));
    NormalFans cache({source});
    const auto start    = Clock::now();
    const auto view     = cache.Evaluate(300);
    const auto compiled = Clock::now();
    for (int i = 301; i <= 500; ++i) {
        Require(cache.Evaluate(i) == view, "Rebuilt an equivalent angle");
    }
    const auto same   = Clock::now();
    auto       smooth = cache.Evaluate(600);
    const auto end    = Clock::now();
    Require(smooth[0]->Vertices().size() == source->Vertices().size(), "Dense fan discontinuity");
    std::cout << "1048576 triangles, cold "
              << std::chrono::duration<double, std::milli>(compiled - start).count()
              << " ms, 200 equivalent "
              << std::chrono::duration<double, std::milli>(same - compiled).count()
              << " ms, changed " << std::chrono::duration<double, std::milli>(end - same).count()
              << " ms\n";
}

/** @brief A selected beveled end cap must have the same coverage as an unobstructed tint. */
void CaptureCap(Isolated& renderer, const std::filesystem::path& folder) {
    const auto box = MakePrimitive(DefaultPrimitive(0, 160));
    auto cage = std::make_shared<Cage>();
    for (const auto& vertex : box.geometry_->Vertices()) {
        const auto p = vertex.position_;
        cage->points_.emplace_back(p.x_, p.y_, p.z_);
    }
    ReadPolygons(*cage, *box.source_);
    PartIds rail;
    for (auto edge : SelectParts(*cage, {.action_ = MeshAction::ALL, .domain_ = 1})) {
        const auto p = cage->points_[edge >> 32];
        const auto q = cage->points_[unsigned(edge)];
        if (p.y < 0 && q.y < 0 && p.z > 0 && q.z > 0) {
            rail.push_back(edge);
        }
    }
    Require(rail.size() == 1, "Missing top rail");
    auto result = EvaluateMesh(
        cage, {.action_ = MeshAction::BEVEL,
               .domain_ = 1,
               .amount_ = 55,
               .segments_ = 16,
               .selected_ = rail});
    Require(bool(result), "Cannot bevel test box");
    PartIds cap;
    for (size_t i = 0; i + 1 < result->cage_->offsets_.size(); ++i) {
        auto ring = result->cage_->Face(i);
        if (ring.size() > 4 && result->cage_->points_[ring.front()].x > 0) {
            cap.push_back(i);
        }
    }
    Require(cap.size() == 1, "Missing beveled end cap");
    const auto patch = HighlightFaces(*result->cage_, cap);
    Require(bool(patch), "Cannot highlight end cap");
    PerspectiveCamera camera(38, .022f, 8000);
    camera.up_.Set(0, 0, 1);
    // At shallow depth slopes a one-unit bias can drop entire tiles on Metal.
    // A final view checks that a nearer opaque face still hides the highlight.
    for (int i = 0; i <= 80; ++i) {
        const bool blocked = i == 80;
        camera.position_.Set(325, -88 - 2.534f * i, 70.1234f + i);
        if (blocked) {
            camera.position_.Set(325, 0, 0);
        }
        camera.LookAt(0, 0, 0);
        auto render = [&](bool reference) {
            Scene scene;
            scene.background_ = Color{.165f, .169f, .18f, 1};
            MeshInspectMaterial clay;
            clay.flat_shaded_ = false;
            clay.color_ = {.78f, .84f, .94f, 1};
            auto base = scene.CreateChild<Mesh>(result->display_, MeshMaterial(clay));
            if (blocked) {
                base->position_.x_ = 20;
            }
            if (!blocked || !reference) {
                auto tint = scene.CreateChild<Mesh>(patch, MeshMaterial(FaceTint(reference)));
                tint->render_order_ = 1;
            }
            if (!reference && i == 12) {
                renderer.SavePng(scene, camera, folder / ("cap-" + std::to_string(i) + ".png"));
            }
            return renderer.RenderToImage(scene, camera);
        };
        const auto a = render(false), b = render(true);
        size_t missing = 0;
        for (size_t j = 0; j < a.pixels_.size(); j += 4) {
            missing += std::abs(int(b.pixels_[j]) - int(a.pixels_[j])) > 10;
        }
        Require(!missing, blocked ? "Tint leaked through solid" : "Missing end cap tint");
    }
}

/** @brief Compare the same real cylinder under flat, 30 and 120 degrees using a requested GPU. */
void Capture(std::string_view name, const std::filesystem::path& folder) {
    IsolatedOptions options;
    if (name == "metal") {
        options.backend_ = Backend::METAL;
    } else if (name == "vulkan") {
        options.backend_ = Backend::VULKAN;
    } else {
        throw std::invalid_argument("Unknown backend");
    }
    Isolated renderer(640, 580, options);
    Require(renderer.GetBackend() == options.backend_, "GPU fallback");
    CaptureCap(renderer, folder);
    Scene scene;
    scene.background_ = Color{.165f, .169f, .18f, 1};
    PerspectiveCamera camera;
    camera.position_.Set(2.15f, -3.05f, 2.25f);
    camera.up_.Set(0, 0, 1);
    camera.LookAt(0, 0, 0);
    const auto source = MakePrimitive(Primitive{
        1, {.84f, 1.6f, 16}
    });
    Require(bool(source.geometry_), "Cylinder generation failed");
    NormalFans          cache({source.geometry_});
    MeshInspectMaterial clay;
    clay.flat_shaded_ = false;
    clay.color_       = {.78f, .84f, .94f, 1};
    clay.roughness_   = .38f;
    clay.metalness_   = .08f;
    auto  node        = scene.CreateChild<Mesh>(source.geometry_, MeshMaterial(clay));
    Scene comparison;
    comparison.background_ = scene.background_;
    int   column           = -1;
    Image previous;
    for (auto angle : {-1, 300, 1200}) {
        node->SetGeometry(cache.Evaluate(angle).front());
        auto sample = comparison.CreateChild<Mesh>(node->GetGeometry(), MeshMaterial(clay));
        sample->position_.x_ = 2.45f * column++;
        auto image           = renderer.RenderToImage(scene, camera);
        Require(previous.pixels_ != image.pixels_, "GPU ignored corner normals");
        previous = std::move(image);
        renderer.SavePng(scene, camera, folder / ("shading-" + std::to_string(angle) + ".png"));
    }
    OrthographicCamera front(-3.675f, 3.675f, 1.47f, -1.47f);
    front.position_.Set(0, -6, 3);
    front.up_.Set(0, 0, 1);
    front.LookAt(0, 0, 0);
    renderer.SavePng(comparison, front, folder / "shading-comparison.png", {1500, 600});
}
}

/** @brief Run the deterministic checks by default, optional dense or offscreen rendering on demand.
 */
int main(int argc, char** argv) {
    try {
        TestConstructionGrid();
        TestFold();
        TestTiles();
        TestModel();
        TestHistory();
        TestDrag();
        TestQueue();
        if (argc == 2 && std::string_view(argv[1]) == "--dense") {
            Dense();
        } else if (argc == 3) {
            Capture(argv[1], argv[2]);
        }
        std::cout << "Sr3D shading tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

/**
 * @file scene-api.cc
 * @brief Verify the public scene and View ownership paths without opening a GPU device.
 */

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/primitives.h"
#include "../../components/nerion/scene/group.h"
#include "../../components/nerion/scene/lod.h"
#include "../../components/nerion/renderable/sprite.h"
#include "../../components/nerion/renderable/line-2.h"
#include "../../components/nerion/renderable/line.h"
#include "../../components/nerion/renderable/points.h"
#include "../../components/nerion/scene/query/raycaster.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/scene/scene-bounds.h"
#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/renderable/reflector.h"

#include <any>
#include <array>
#include <chrono>
#include <algorithm>
#include <string_view>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Turn a failed API invariant into the CPU test's diagnostic.
 * @param condition Expected result from an operation.
 * @param message Diagnostic to print when the expectation fails.
 */
void Expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check that every world box corner projects inside the fitted lens and depth range.
 * @param camera Camera after a successful fit.
 * @param node Subtree fitted by the camera.
 * @param aspect Width divided by height of the target.
 * @param padding Requested projected margin factor.
 */
void VerifyFramedProjection(const Camera& camera, const Object3D& node, float aspect, float padding) {
    const auto bounds = SceneBounds::From(node).value();
    const auto [eye, direction, upHint] = camera.Pose();
    const auto dot = [](Vec3 left, Vec3 right) {
        return double(left.x_) * right.x_ + double(left.y_) * right.y_ + double(left.z_) * right.z_;
    };
    const auto unit = [&](Vec3 vector) {
        const auto magnitude = std::sqrt(dot(vector, vector));
        return Vec3{float(vector.x_ / magnitude), float(vector.y_ / magnitude),
                    float(vector.z_ / magnitude)};
    };
    const auto cross = [](Vec3 a, Vec3 b) {
        return Vec3{a.y_ * b.z_ - a.z_ * b.y_, a.z_ * b.x_ - a.x_ * b.z_,
                    a.x_ * b.y_ - a.y_ * b.x_};
    };
    const auto forward = unit(direction);
    const auto right   = unit(cross(forward, upHint));
    const auto up      = cross(right, forward);
    const auto [left, rightPlane, bottom, top] = camera.Bounds(aspect);
    for (float x : {bounds.minimum_.x_, bounds.maximum_.x_}) {
        for (float y : {bounds.minimum_.y_, bounds.maximum_.y_}) {
            for (float z : {bounds.minimum_.z_, bounds.maximum_.z_}) {
                const Vec3 relative{x - eye.x_, y - eye.y_, z - eye.z_};
                const auto depth = dot(relative, forward);
                Expect(depth > camera.NearPlane() && depth < camera.FarPlane(),
                       "Fitted bounds cross the camera depth interval");
                const auto factor = camera.IsOrthographic() ? 1.0 : camera.NearPlane() / depth;
                const auto nx = 2 * (dot(relative, right) * factor - left) / (rightPlane - left) - 1;
                const auto ny = 2 * (dot(relative, up) * factor - bottom) / (top - bottom) - 1;
                Expect(std::abs(nx) <= 1 / padding + 0.002 && std::abs(ny) <= 1 / padding + 0.002,
                       "Fitted bounds were outside the padded View");
            }
        }
    }
}

/**
 * @brief Exercise framing through both camera classes with actual scene hierarchies.
 */
void VerifyCameraFraming() {
    Scene scene;
    const auto parent = scene.CreateChild<Group>();
    parent->position_.Set(22, -18, 13);
    parent->rotation_.y_ = 0.26f;
    const auto model = parent->CreateChild<Mesh>(Geometry::Box());
    model->scale_.Set(30, 12, 4);
    const auto hidden = parent->CreateChild<Mesh>(Geometry::Box());
    hidden->position_.Set(-1000, 0, 0);
    hidden->visible_ = false;

    constexpr PixelSize portrait{300, 1000};
    constexpr float padding = 1.15f;
    PerspectiveCamera perspective;
    perspective.position_.Set(2, 3, 4);
    perspective.SetZoom(1.3f);
    Expect(perspective.Frame(*parent, portrait, padding), "Perspective framing failed");
    VerifyFramedProjection(perspective, *parent, 0.3f, padding);
    Expect(perspective.Zoom() == 1.3f, "Perspective framing replaced the authored zoom");

    // An off-center tile needs both a different distance and a lateral center adjustment.
    perspective.SetFilmOffset(6);
    perspective.SetViewOffset(2000, 1000, 360, 110, 640, 480);
    Expect(perspective.Frame(*model, 4.0f / 3, padding), "Asymmetric perspective framing failed");
    VerifyFramedProjection(perspective, *model, 4.0f / 3, padding);

    OrthographicCamera orthographic{-9, 2, 3, -4};
    orthographic.SetViewOffset(1500, 1000, 300, 80, 800, 500);
    Expect(orthographic.Frame(*parent), "Orthographic framing failed");
    VerifyFramedProjection(orthographic, *parent, 1, 1.1f);

    // Styled glTF cameras can have a rotated, nonuniformly scaled parent.
    const auto mount = scene.CreateChild<Group>();
    mount->position_.Set(7, 4, -2);
    mount->rotation_.Set(0.32f, -0.51f, 0.18f);
    mount->scale_.Set(2, 0.7f, 3);
    PerspectiveCamera mounted;
    mounted.SetMount(mount);
    Expect(mounted.Frame(*parent), "Mounted camera framing failed");
    VerifyFramedProjection(mounted, *parent, 1, 1.1f);
    Expect(mounted.Mount() == mount, "Framing detached the camera's mount");

    // A model far smaller than the default near plane must still be visible after framing.
    const auto tiny = scene.CreateChild<Mesh>(Geometry::Box());
    tiny->scale_.Set(0.0002f, 0.0001f, 0.0003f);
    PerspectiveCamera close;
    close.position_.Set(0, 0, 0);
    Expect(close.Frame(*tiny), "Framing a miniature with coincident eye and target failed");
    VerifyFramedProjection(close, *tiny, 1, 1.1f);

    const float priorNear = close.NearPlane();
    const auto priorEye = close.position_;
    const Group empty;
    Expect(!close.Frame(empty) && !close.Frame(*tiny, PixelSize{0, 20}) &&
               close.NearPlane() == priorNear && close.position_.z_ == priorEye.z_,
           "Skipping an empty fit changed the camera");
}

/**
 * @brief Verify Scene quality defaults and explicit Scene and View override precedence.
 */
void VerifyHighQualityRendering() {
    Scene                   scene;
    const PerspectiveCamera camera;
    SceneView                inherited{scene, camera};
    SceneView                local{scene, camera};
    local.SetScreenSpaceReflections(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    Expect(!scene.IsHighQualityRenderingEnabled() && !inherited.ScreenSpaceIndirectLight(),
           "High quality must be opt-in");

    scene.SetHighQualityRendering();
    Expect(scene.IsHighQualityRenderingEnabled() && inherited.ScreenSpaceIndirectLight() &&
               inherited.ScreenSpaceIndirectLight()->history_weight_ > 0 &&
               inherited.ScreenSpaceReflections() &&
               inherited.ScreenSpaceReflections()->history_weight_ > 0 &&
               inherited.ScreenSpaceReflections()->prefilter_rough_reflections_,
           "Enabling high quality must update existing Views with temporal lighting defaults");
    Expect(!inherited.ScreenSpaceAmbientOcclusion() && !local.ScreenSpaceReflections(),
           "The preset must honor explicit Scene and View disables");

    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{.strength_ = 0.5f});
    scene.SetHighQualityRendering(false);
    Expect(!inherited.ScreenSpaceReflections() && inherited.ScreenSpaceIndirectLight() &&
               inherited.ScreenSpaceIndirectLight()->strength_ == 0.5f,
           "Turning off the preset must retain authored lighting");

    scene.ResetScreenSpaceLighting();
    scene.SetHighQualityRendering(true);
    Expect(inherited.ScreenSpaceAmbientOcclusion() && inherited.ScreenSpaceIndirectLight() &&
               inherited.ScreenSpaceIndirectLight()->strength_ == 1 && !local.ScreenSpaceReflections(),
           "Resetting Scene overrides must restore defaults while preserving local overrides");
}

/**
 * @brief Exercise construction, insertion, and safe reuse of an externally held child.
 */
void VerifyChildLifetime() {
    Scene scene;
    auto  cube = scene.CreateChild<Mesh>(Geometry::Box());
    Expect(cube->Parent() == &scene, "CreateChild must attach its new mesh");
    Expect(scene.Children().size() == 1, "CreateChild inserted the wrong number of meshes");
    Expect(scene.Remove(*cube), "The new mesh must be removable from its parent");
    Expect(cube->Parent() == nullptr, "The mesh handle must survive detachment");
    Expect(cube->GetGeometry() != nullptr, "Detachment released the mesh's geometry");

    // A failed mesh constructor must leave the parent ready to accept a subsequent valid child.
    try {
        scene.CreateChild<Mesh>(nullptr);
        throw std::runtime_error("CreateChild accepted a mesh without geometry");
    } catch (const std::invalid_argument&) {
        Expect(scene.Children().empty(), "A failed CreateChild changed the scene tree");
    }
    scene.Add(cube);
    Expect(cube->Parent() == &scene, "The detached mesh cannot be added back");
}

/**
 * @brief Exercise DOM insertion, identity, cycles, reparenting and ownership after removal.
 */
void VerifyDomTrees() {
    Scene      scene;
    const auto group    = std::make_shared<Group>();
    const auto box      = std::make_shared<BoxGeometry>();
    const auto first    = std::make_shared<Mesh>(box);
    const auto second   = std::make_shared<Mesh>(box);
    first->position_.x_ = 2;
    scene.AppendChild(group);
    group->AppendChild(first);
    group->InsertBefore(second, first.get());
    Expect(
        group->FirstChild() == second.get() && second->NextSibling() == first.get() &&
            first->PreviousSibling() == second.get(),
        "Scene DOM sibling order is incorrect");
    group->AppendChild(second);
    Expect(
        group->LastChild() == second.get() && group->Children().size() == 2,
        "AppendChild must move an existing child instead of duplicating it");
    scene.AppendChild(first);
    Expect(
        first->ParentNode() == &scene && first->position_.x_ == 2 &&
            group->FirstChild() == second.get(),
        "Scene DOM reparent lost state");
    try {
        second->AppendChild(group);
        throw std::runtime_error("Scene DOM accepted a cycle");
    } catch (const std::invalid_argument&) {
        Expect(
            scene.Contains(*second) && group->ParentNode() == &scene,
            "Cycle rejection changed scene ownership");
    }
    const auto old = scene.ReplaceChild(second, *first);
    Expect(
        old == first && !old->ParentNode() && group->Children().empty(),
        "Replacing with a node from another parent orphaned the wrong child");
    second->Remove();
    Expect(
        !second->ParentNode() && scene.Children().size() == 1,
        "Self-removal left a stale scene link");

    const auto root         = std::make_shared<ViewGroup>();
    const auto destination  = std::make_shared<ViewGroup>();
    const auto backdrop     = std::make_shared<View>();
    auto       leaf         = std::make_shared<View>();
    const auto leafObserver = std::weak_ptr{leaf};
    root->AppendChild(destination);
    root->AppendChild(backdrop);
    root->InsertBefore(leaf, backdrop.get());
    destination->AppendChild(*leaf);
    Expect(
        root->Contains(*leaf) && leaf->ParentNode() == destination.get() &&
            destination->FirstChild() == leaf.get(),
        "View DOM reparent changed node identity");
    try {
        destination->AppendChild(root);
        throw std::runtime_error("View DOM accepted a cycle");
    } catch (const std::invalid_argument&) {
        Expect(
            root->ParentNode() == nullptr && destination->ParentNode() == root.get(),
            "View cycle rejection changed the tree");
    }
    const auto detached = destination->ReplaceChild(backdrop, *leaf);
    Expect(
        detached == leaf && !detached->ParentNode() && backdrop->ParentNode() == destination.get(),
        "View replacement did not keep the detached node alive");
    leaf.reset();
    Expect(!leafObserver.expired(), "The returned removal handle lost its View");
    root->Clear();
    Expect(!destination->ParentNode(), "Clearing the tree left a borrowed parent link");
    const auto edge = std::make_shared<EdgesGeometry>(*box);
    Expect(edge->IsLine() && edge->DrawElementCount() == 24, "Direct edge construction is invalid");
}

/**
 * @brief Check application metadata on detached, moved and published scene elements.
 */
void VerifyUserData() {
    Scene scene;
    const auto geometry = Geometry::Box();
    MeshStandardMaterial pbr;
    pbr.user_data_ = std::string{"steel"};
    const auto mesh = scene.CreateChild<Mesh>(geometry, pbr);
    Expect(!mesh->user_data_.has_value() && !scene.user_data_.has_value(),
           "New scene nodes must have independent empty user data");
    mesh->user_data_ = 42;

    // Removing a node must preserve both its metadata and the metadata of shared resources.
    const auto detached = scene.RemoveChild(*mesh);
    geometry->user_data_ = 7u;
    Expect(std::any_cast<int>(detached->user_data_) == 42 &&
               std::any_cast<unsigned>(mesh->GetGeometry()->user_data_) == 7u,
           "Detaching a mesh lost node or shared geometry user data");
    const auto texture = std::make_shared<const Texture>(
        Image{{1, 1}, {255, 255, 255, 255}});
    texture->user_data_ = std::string{"white"};
    Expect(std::any_cast<std::string>(texture->user_data_) == "white",
           "Const texture handles must expose editable user data");

    // Publication copies drawable settings without holding the user's value in GPU recordings.
    auto& material = mesh->GetMaterial();
    material.Standard()->roughness_ = 0.3f;
    material.map_ = texture;
    material.MarkNeedsUpdate();
    material.user_data_ = std::string{"matte steel"};
    Expect(std::any_cast<std::string>(pbr.user_data_) == "steel" &&
               std::any_cast<std::string>(material.user_data_) == "matte steel" &&
               !material.Published().user_data_.has_value() &&
               material.Published().map_ == texture &&
               material.Published().Standard()->roughness_ == 0.3f && material.Version() == 1,
           "User data leaked into a material publication or edited the original value");

    PerspectiveCamera camera{45, 0.1f, 100};
    camera.user_data_ = 3;
    SceneView source{scene, camera};
    source.user_data_ = std::string{"preview"};
    ViewGroup root;
    auto& child = root.Add(std::move(source));
    const auto* name = std::any_cast<std::string>(&child.user_data_);
    Expect(name && *name == "preview" && !std::any_cast<int>(&child.user_data_) &&
               std::any_cast<int>(camera.user_data_) == 3,
           "Moving a View lost its metadata or changed camera metadata");
    child.user_data_.reset();
    Expect(!child.user_data_.has_value(), "Application data was not cleared");

    LineMaterial line;
    PointsMaterial points;
    line.user_data_ = 4;
    points.user_data_ = 5;
    Expect(!line.CopyRenderState().user_data_.has_value() && std::any_cast<int>(points.user_data_) == 5,
           "Primitive material user data is unavailable or was copied into a render recording");
}

/**
 * @brief Pick scene geometry through two camera projections and verify node and instance data.
 */
void VerifyRaycaster() {
    Scene      scene;
    const auto parent             = std::make_shared<Group>();
    parent->position_.x_          = 0.25f;
    const auto              plane = std::make_shared<PlaneGeometry>(2, 2, 128, 128);
    const MeshBasicMaterial surface{.side_ = MaterialSide::FRONT};
    const auto              front = std::make_shared<Mesh>(plane, surface);
    const auto              back  = std::make_shared<Mesh>(plane, surface);
    front->position_.z_           = 1;
    back->position_.z_            = -1;
    scene.AppendChild(parent);
    parent->AppendChild(back);
    parent->AppendChild(front);
    const auto position = front->WorldPosition();
    Expect(
        position.x_ == 0.25f && position.z_ == 1 && front->WorldToLocal(position).x_ == 0,
        "World and local position helpers lost an ancestor transform");

    PerspectiveCamera perspective;
    perspective.position_.z_ = 4;
    Raycaster picker;
    picker.SetFromCamera({0.043f, 0.07f}, perspective, 1);
    const auto hits = picker.IntersectObject(scene);
    Expect(
        hits.size() == 2 && hits.front().object_ == front.get() &&
            hits.back().object_owner_ == back && hits.front().distance_ < hits.back().distance_ &&
            hits.front().uv_ && hits.front().barycentric_ && hits.front().face_index_ &&
            hits.front().normal_ && hits.front().normal_->z_ > 0.99f,
        "Scene ray missed a dense mesh, sorted incorrectly, or lost intersection data");
    picker.far_ = 3.5;
    Expect(
        picker.IntersectObjects(scene.Children()).size() == 1,
        "Ray far bound did not reject the farther mesh");
    picker.layers_.Set(2);
    Expect(picker.IntersectObject(scene).empty(), "Picking ignored its layer mask");
    front->layers_.Enable(2);
    front->visible_ = false;
    Expect(
        picker.IntersectObject(scene).size() == 1,
        "Default ray query must use layers even on a hidden node");
    picker.visible_only_ = true;
    Expect(picker.IntersectObject(scene).empty(), "Visible-only picking hit a hidden node");
    front->visible_ = true;

    Scene            instances;
    const auto       instanced = std::make_shared<InstancedMesh>(plane, surface, 2);
    const std::array offsets{
        Vec3{-1.3f, 0, 0},
        Vec3{ 1.3f, 0, 0}
    };
    instanced->SetTranslations(offsets);
    instances.AppendChild(instanced);
    OrthographicCamera camera{-2, 2, 2, -2};
    camera.position_.z_ = 4;
    picker.layers_.Set(0);
    picker.far_ = 10;
    picker.SetFromCamera({0.63f, 0.077f}, camera, 1);
    const auto slots = picker.IntersectObject(instances);
    Expect(
        slots.size() == 1 && slots.front().instance_id_ == 1 &&
            std::abs(slots.front().distance_ - 4) < 1e-5 &&
            std::abs(slots.front().point_.x_ - 1.26f) < 1e-5,
        "Orthographic picking did not use the matching instance and world point");
    picker.Set({1.26f, 0.15f, -4}, {0, 0, 1});
    Expect(picker.IntersectObject(instances).empty(), "Front-face picking accepted the back side");

    const Ray ray{
        {0, 0,  4},
        {0, 0, -2}
    };
    const Box3 box{
        {-1, -1, -1},
        { 1,  1,  1}
    };
    const Sphere sphere{
        {0, 0, 0},
        1
    };
    const Plane surfacePlane{
        {0, 0, 2},
        0
    };
    const auto boxHit    = ray.IntersectBox(box);
    const auto sphereHit = ray.IntersectSphere(sphere);
    const auto planeHit  = ray.IntersectPlane(surfacePlane);
    Expect(
        box.ContainsPoint({0, 0, 0}) && sphere.ContainsPoint({0, 0, 0}) && boxHit &&
            boxHit->z_ == 1 && sphereHit && std::abs(sphereHit->z_ - 1) < 1e-5 && planeHit &&
            planeHit->z_ == 0 && ray.DistanceToPoint({2, 0, 0}) == 2,
        "Standalone ray should intersect box, sphere and plane at their visible faces");
}

/**
 * @brief Match the camera-facing sprite and pick only the selected LOD alternative.
 */
void VerifyCameraDependentPicking() {
    Scene      scene;
    const auto marker = std::make_shared<Sprite>();
    marker->scale_.Set(1.5f, 0.75f, 1);
    marker->center_             = {0, 0};
    marker->material_.rotation_ = 1.57079632679f;
    scene.AppendChild(marker);
    OrthographicCamera camera{-2, 2, 2, -2};
    camera.position_.z_ = 4;
    Raycaster ray;
    ray.SetFromCamera({-0.09375f, 0.1875f}, camera, 1);
    const auto sprites = ray.IntersectObject(scene);
    Expect(
        sprites.size() == 1 && sprites[0].object_owner_ == marker && sprites[0].uv_ &&
            std::abs(sprites[0].uv_->x_ - 0.25f) < 1e-6f &&
            std::abs(sprites[0].uv_->y_ - 0.75f) < 1e-6f,
        "Picking disagreed with the sprite anchor, scale or camera rotation");
    ray.Set({-0.1875f, 0.375f, 4}, {0, 0, -1});
    Expect(ray.IntersectObject(scene).empty(), "A sprite should require camera placement");
    ray.SetCamera(camera);
    Expect(
        ray.IntersectObject(scene).size() == 1,
        "An explicit camera did not restore Sprite picking");

    Scene      world;
    const auto lod   = std::make_shared<LOD>();
    const auto shape = std::make_shared<PlaneGeometry>();
    const auto near  = std::make_shared<Mesh>(shape);
    const auto far   = std::make_shared<Mesh>(shape);
    lod->AddLevel(near, 0).AddLevel(far, 6);
    world.AppendChild(lod);
    ray.SetFromCamera({0.071f, -0.053f}, camera);
    auto hits = ray.IntersectObject(world);
    Expect(hits.size() == 1 && hits[0].object_owner_ == near, "Near pick selected the wrong LOD");
    camera.position_.z_ = 8;
    ray.SetFromCamera({0.071f, -0.053f}, camera);
    hits = ray.IntersectObject(world);
    Expect(hits.size() == 1 && hits[0].object_owner_ == far, "Far pick selected the wrong LOD");
    lod->auto_update_ = false;
    lod->SetLevel(0);
    hits = ray.IntersectObject(world);
    Expect(hits.size() == 1 && hits[0].object_owner_ == near, "Pick ignored the manual LOD level");
}

/**
 * @brief Check merge order across multiple worker chunks while many point candidates miss.
 */
void VerifyPickingChunkOrder() {
    Scene                    scene;
    std::vector<PointVertex> points(
        17000,
        PointVertex{
            {3, 0, 0}
    });
    points[1].position_     = {0.05f, 0, 0};
    points[8195].position_  = {-0.05f, 0, 0};
    points[16924].position_ = {0, 0, 1};
    const auto cloud = std::make_shared<Points>(std::make_shared<Geometry>(std::move(points)));
    scene.AppendChild(cloud);
    Raycaster ray{
        {0, 0,  4},
        {0, 0, -1}
    };
    ray.point_threshold_ = 0.1;
    const auto hits      = ray.IntersectObject(scene);
    Expect(
        hits.size() == 3 && hits[0].index_ == 16924 && hits[1].index_ == 1 &&
            hits[2].index_ == 8195 && hits[1].object_owner_ == cloud,
        "Dense point picking lost nearest order or authored order for equal distances");

    Scene      placements;
    const auto mesh = std::make_shared<InstancedMesh>(
        std::make_shared<PlaneGeometry>(), MeshBasicMaterial{}, 512);
    std::vector<Vec3> translations(512, {2, 0, 0});
    translations[255] = {0, 0, 0};
    translations[511] = {0, 0, 1};
    mesh->SetTranslations(translations);
    placements.AppendChild(mesh);
    ray.Set({0.123f, 0.037f, 4}, {0, 0, -1});
    const auto slots = ray.IntersectObject(placements);
    Expect(
        slots.size() == 2 && slots[0].instance_id_ == 511 && slots[1].instance_id_ == 255,
        "Parallel instance picking missed an active slot or changed the sorted result");
}

/**
 * @brief Time repeatable scene picks on a dense mesh, reporting a result checksum and median.
 */
void BenchmarkRaycaster() {
    Scene              scene;
    constexpr unsigned kCells = 512;
    const auto mesh = std::make_shared<Mesh>(std::make_shared<PlaneGeometry>(4, 4, kCells, kCells));
    scene.AppendChild(mesh);
    OrthographicCamera camera{-2, 2, 2, -2};
    camera.position_.z_ = 4;
    Raycaster              ray;
    std::array<double, 35> milliseconds{};
    std::uint64_t          checksum = 0;
    for (std::size_t i = 0; i < milliseconds.size() + 5; ++i) {
        const auto x = -0.8f + float((i * 1237 + 11) % 1601) * 0.001f;
        const auto y = -0.8f + float((i * 3511 + 23) % 1597) * 0.001f;
        ray.SetFromCamera({x, y}, camera);
        const auto start   = std::chrono::steady_clock::now();
        const auto hits    = ray.IntersectObject(scene);
        const auto elapsed = std::chrono::steady_clock::now() - start;
        Expect(hits.size() == 1 && hits[0].face_index_, "Benchmark ray missed its surface");
        checksum = checksum * 1099511628211u + *hits[0].face_index_;
        if (i >= 5) {
            milliseconds[i - 5] = std::chrono::duration<double, std::milli>{elapsed}.count();
        }
    }
    std::ranges::sort(milliseconds);
    std::cout << 2 * kCells * kCells << " triangles, p50 " << milliseconds[milliseconds.size() / 2]
              << " ms, checksum " << checksum << '\n';
}

/**
 * @brief Validate publishing fields and vertices without changing held render snapshots.
 */
void VerifyVersionedData() {
    const auto material = std::make_shared<MeshMaterial>(MeshStandardMaterial{});
    Expect(material->Version() == 0 && !material->PublishedSnapshot(), "Default material version");
    material->MarkNeedsUpdate();
    const auto first                 = material->PublishedSnapshot();
    material->Standard()->roughness_ = 0.2f;
    Expect(
        material->PublishedSnapshot() == first &&
            material->Published().Standard()->roughness_ != 0.2f,
        "Staged material values escaped before publication");
    material->MarkNeedsUpdate();
    Expect(
        material->Version() == 2 && material->PublishedSnapshot() != first &&
            material->Published().Standard()->roughness_ == 0.2f &&
            first->Standard()->roughness_ != 0.2f,
        "Material publication changed earlier draw data or skipped the version increment");

    const auto geometry = std::make_shared<PlaneGeometry>();
    const auto original = Geometry::Snapshot(geometry);
    auto       vertices = geometry->EditVertices();
    vertices.front().position_.x_ -= 2;
    Expect(
        geometry->Vertices().front().position_.x_ == -0.5f &&
            Geometry::Snapshot(geometry) == original,
        "Staged vertex data changed an already published geometry");
    geometry->MarkNeedsUpdate();
    Expect(
        geometry->Vertices().front().position_.x_ == -2.5f &&
            original->Vertices().front().position_.x_ == -0.5f,
        "MarkNeedsUpdate did not publish an independent geometry revision");
    geometry->ComputeVertexNormals();
    Expect(geometry->Vertices().front().normal_.z_ > 0.99f, "Normal generation lost face winding");
    geometry->Scale(2, 1, 1);
    geometry->Center();
    const auto centered = geometry->LocalBounds();
    Expect(
        centered && centered->center_.x_ == 0 && centered->maximum_.x_ == 3,
        "Transform and centering helpers left the wrong geometry bounds");
}

/**
 * @brief Exercise the application-facing edit path while another Mesh shares the source geometry.
 */
void VerifyMeshEditing() {
    const auto  plane = Geometry::Plane();
    MorphTarget target;
    target.relative_ = false;
    for (const auto& vertex : plane->Vertices()) {
        auto position = vertex.position_;
        position.x_ += 2;
        target.positions_.push_back(position);
    }
    const auto geometry = std::make_shared<const Geometry>(
        std::vector<Vertex>{plane->Vertices().begin(), plane->Vertices().end()},
        std::vector<std::uint32_t>{plane->Indices().begin(), plane->Indices().end()},
        std::vector<SkinVertex>{},
        std::vector{target});
    geometry->SetDrawRange(0, 3);
    geometry->AddGroup(0, 3);
    Scene scene;
    auto  mesh    = std::make_shared<Mesh>(geometry);
    auto  sibling = scene.CreateChild<Mesh>(geometry);
    mesh->SetMaterial(MeshStandardMaterial{});
    mesh->material_.Standard()->roughness_ = 0.25f;
    mesh->cast_shadow_ = mesh->receive_shadow_ = true;
    mesh->SetOpacity(0.5f);
    const RigidBodyOptions body{.mass_ = 2.0f, .friction_ = 0.3f};
    const auto             collider = Collider::Box({1, 1, 1});
    mesh->SetPhysics(collider, body);
    scene.Add(mesh);
    mesh->SetMorphWeight(0, 0.5f);
    const auto weights  = mesh->GetMorphWeights();
    auto       vertex   = geometry->Vertices().front();
    vertex.position_.x_ = 2.0f;
    mesh->SetVertices(std::span{&vertex, 1});
    const auto snapshot = mesh->GetGeometry();
    Expect(
        snapshot != geometry && sibling->GetGeometry() == geometry,
        "A vertex edit must publish independent geometry");
    Expect(
        snapshot->LocalBounds()->maximum_.x_ == 2.0f &&
            snapshot->GetDrawRange() == geometry->GetDrawRange() &&
            snapshot->Groups().size() == 1 &&
            snapshot->Indices().size() == geometry->Indices().size(),
        "A vertex edit changed connectivity or left stale bounds");
    Expect(
        mesh->GetMorphWeights() == weights &&
            snapshot->MorphTargets()[0].positions_[0].x_ + vertex.position_.x_ ==
                target.positions_[0].x_,
        "A vertex edit lost the absolute Morph pose or its live weights");
    vertex.uv_.x_ = std::numeric_limits<float>::infinity();
    try {
        mesh->SetVertices(std::span{&vertex, 1});
        throw std::runtime_error("A vertex edit accepted nonfinite attributes");
    } catch (const std::invalid_argument&) {
        Expect(mesh->GetGeometry() == snapshot, "Failed validation replaced live geometry");
    }
    mesh->SetGeometry(Geometry::Box());
    Expect(
        !mesh->GetMorphWeights() && mesh->Parent() == &scene &&
            mesh->material_.Standard()->roughness_ == 0.25f && mesh->Opacity() == 0.5f &&
            mesh->cast_shadow_ && mesh->receive_shadow_ && mesh->GetPhysics()->options_ == body &&
            mesh->GetPhysics()->collider_ == collider,
        "Geometry replacement changed authored node settings or retained stale Morph weights");

    InstancedMesh instances{geometry, MeshBasicMaterial{}, 2};
    instances.SetMorphAt(0, std::array{0.5f});
    instances.SetGeometry(plane);
    Expect(
        instances.GetMorphAt(0).empty() && instances.Count() == 2,
        "Geometry replacement retained incompatible per-instance Morph state");

    Reflector mirror{plane};
    auto      lifted    = plane->Vertices().front();
    lifted.position_.z_ = 0.25f;
    try {
        mirror.SetVertices(std::span{&lifted, 1});
        throw std::runtime_error("A vertex edit made a mirror nonplanar");
    } catch (const std::invalid_argument&) {
        Expect(mirror.GetGeometry() == plane, "A rejected mirror edit replaced the original plane");
    }
}

/**
 * @brief Replace shared vertex streams without modifying earlier draw snapshots.
 */
void VerifyGeometryAttributes() {
    const auto geometry = Geometry::Plane();
    const auto original = Geometry::Snapshot(geometry);
    const Mesh first{geometry};
    const Mesh second{geometry};
    Expect(original->Vertices().data() == geometry->Vertices().data(), "Snapshot copied vertices");

    std::array<Vec3, 4> positions;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        positions[i] = geometry->Vertices()[i].position_;
        positions[i].x_ += 2;
    }
    geometry->SetPositions(positions);
    Expect(
        first.GetGeometry() == second.GetGeometry() &&
            second.GetGeometry()->LocalBounds()->center_.x_ == 2 &&
            original->LocalBounds()->center_.x_ == 0,
        "Shared position replacement did not preserve the old draw's bounds");

    const std::array normals{
        Vec3{0, 1, 0},
        Vec3{0, 1, 0},
        Vec3{0, 1, 0},
        Vec3{0, 1, 0}
    };
    const std::array uv{
        Vec2{0.25f, 0.75f},
        Vec2{0.25f, 0.75f},
        Vec2{0.25f, 0.75f},
        Vec2{0.25f, 0.75f}
    };
    geometry->SetNormals(normals);
    geometry->SetUVs(uv);
    geometry->SetUVs(uv, 1);
    const auto updated = Geometry::Snapshot(geometry);
    Expect(
        updated != original && updated == Geometry::Snapshot(geometry) &&
            updated->Vertices().front().normal_.y_ == 1 &&
            updated->Vertices().front().uv_.x_ == 0.25f &&
            updated->SecondaryUvs().front()[0].y_ == 0.75f &&
            original->Vertices().front().normal_.z_ == 1,
        "Shared attribute edits lost an independent stream or reused stale GPU identity");

    try {
        geometry->SetIndices(std::array{0u, 1u, 20u});
        throw std::runtime_error("Geometry accepted an out-of-range index");
    } catch (const std::invalid_argument&) {
        Expect(Geometry::Snapshot(geometry) == updated, "An invalid edit replaced live geometry");
    }
    geometry->SetDrawRange(0, 6);
    geometry->SetIndices(std::array{0u, 1u, 2u});
    Expect(
        geometry->GetDrawRange().count_ == 3 && updated->Indices().size() == 6,
        "Shortening the index order modified recorded indices or exceeded the new range");

    const auto       resized = Geometry::Plane();
    const auto       old     = Geometry::Snapshot(resized);
    const std::array triangle{old->Vertices()[0], old->Vertices()[1], old->Vertices()[2]};
    resized->SetDrawRange(0);
    resized->SetData(triangle);
    Expect(
        resized->Vertices().size() == 3 && resized->Indices().empty() &&
            resized->GetDrawRange().count_ == 3 && old->Vertices().size() == 4,
        "Resizing shared geometry did not publish a complete new version");

    const auto empty = Geometry::Create();
    Expect(empty->GetDrawRange().count_ == 0, "Empty geometry unexpectedly recorded a draw");
    empty->SetData(triangle);
    Expect(
        empty->Vertices().size() == 3 && empty->GetDrawRange().count_ == 3,
        "Uploading the first vertices did not activate empty geometry");
}

/**
 * @brief Verify runtime target replacement, independent weights and point overlay ownership.
 */
void VerifyRuntimeMorphTargets() {
    auto base = Geometry::Plane();
    base->SetDrawRange(0, 3);
    base->AddGroup(0, 3);
    std::array<MorphTarget, 2> targets;
    targets[0].name_     = "Lift";
    targets[0].relative_ = false;
    targets[1].name_     = "Tilt";
    for (const auto& vertex : base->Vertices()) {
        auto position = vertex.position_;
        position.z_ += 1 + position.x_;
        targets[0].positions_.push_back(position);
        targets[1].normals_.push_back({1, 0, 0});
    }

    auto mesh = std::make_shared<Mesh>(base);
    mesh->SetMorphTargets(targets);
    const auto geometry = mesh->GetGeometry();
    Expect(
        geometry != base && base->MorphTargets().empty() &&
            geometry->GetDrawRange() == base->GetDrawRange() && geometry->Groups().size() == 1,
        "Replacing targets changed the source or lost the draw range");
    Mesh sibling(geometry);
    mesh->SetMorphWeight("Lift", -0.5f);
    Expect(
        sibling.GetMorphWeights()->Values()[0] == 0, "Sibling meshes must own independent poses");

    /*
     * Index expansion must preserve repeated vertices and empty point channels.
     * A normal-only slot still occupies an entry in the shared weights.
     */
    auto        overlay = mesh->CreateChild<Points>(*mesh, PointsMaterial{}, true);
    const auto& points  = *overlay->GetGeometry();
    Expect(
        points.GetDrawRange() == base->GetDrawRange() &&
            points.PointVertices().size() == base->Indices().size() &&
            points.PointUvs().size() == points.PointVertices().size() &&
            points.MorphTargets().size() == 2 && points.MorphTargets()[1].positions_.empty(),
        "Point overlay lost indexed attributes or reordered channels");
    for (std::size_t i = 0; i < base->Indices().size(); ++i) {
        const auto& vertex = base->Vertices()[base->Indices()[i]];
        Expect(
            points.PointVertices()[i].position_.x_ == vertex.position_.x_ &&
                points.PointUvs()[i].y_ == vertex.uv_.y_ &&
                points.MorphTargets()[0].positions_[i].z_ == 1 + vertex.position_.x_,
            "Point overlay drifted from the source vertex indices");
    }
    overlay->SetMorphWeight("Tilt", 1.25f);
    const auto pose = mesh->GetMorphWeights();
    Expect(
        overlay->GetMorphWeights() == pose && pose->Values()[1] == 1.25f,
        "Point overlay did not share the mesh pose");

    /*
     * A rejected edit must leave all previously submitted draw data usable.
     */
    const auto reject = [&] {
        try {
            mesh->SetMorphTargets(targets);
        } catch (const std::invalid_argument&) {
            return mesh->GetGeometry() == geometry && mesh->GetMorphWeights() == pose;
        }
        return false;
    };
    targets[1].normals_.front().x_ = std::numeric_limits<float>::infinity();
    Expect(reject(), "A nonfinite morph normal reached a live geometry");
    targets[1].normals_.clear();
    targets[1].positions_.resize(base->Vertices().size());
    targets[1].positions_.front().z_ = std::numeric_limits<float>::quiet_NaN();
    Expect(reject(), "A nonfinite position replaced an active mesh pose");
    targets[1].positions_.clear();
    targets[0].positions_.pop_back();
    Expect(reject(), "A partial target replaced an active mesh pose");
    bool missing = false;
    try {
        mesh->SetMorphWeight("Unknown", 1);
    } catch (const std::out_of_range&) {
        missing = true;
    }
    Expect(missing && pose->Values()[0] == -0.5f, "An unknown name modified the current pose");
    mesh->SetMorphTargets({});
    Expect(
        !mesh->GetMorphWeights() && mesh->GetGeometry()->MorphTargets().empty() &&
            overlay->GetMorphWeights() == pose && sibling.GetGeometry() == geometry,
        "Clearing a pose invalidated existing consumers");
    const std::weak_ptr<Mesh> parent = mesh;
    mesh.reset();
    Expect(
        parent.expired() && overlay->GetMorphWeights()->Values()[0] == -0.5f,
        "Linked point weights must remain usable without retaining the source node");
}

/**
 * @brief Check loop closure and point attributes after replacing a named target.
 */
void VerifyMorphDrawOrder() {
    Geometry empty(PrimitiveTopology::TRIANGLES, {});
    Expect(!empty.WithMorphTargets({})->LocalBounds(), "Empty geometry gained culling bounds");
    Geometry loop(
        PrimitiveTopology::LINE_LOOP,
        std::vector<Vertex>{{{0, 0, 0}}, {{1, 0, 0}}, {{1, 1, 0}}},
        std::vector<std::uint32_t>{1, 2, 0});
    std::array<MorphTarget, 1> targets;
    targets.front().name_      = "Rise";
    targets.front().positions_ = {
        {0, 1, 0},
        {0, 2, 0},
        {0, 3, 0}
    };
    auto path = loop.WithMorphTargets(targets);
    Line line(path);
    line.SetMorphWeight("Rise", 0.75f);
    Expect(
        line.GetMorphWeights()->Values().front() == 0.75f &&
            std::ranges::equal(path->Indices(), loop.Indices()) && path->Indices().size() == 4,
        "Replacing line targets duplicated a loop segment or lost the channel name");

    Geometry cloud(
        std::vector<PointVertex>(3),
        std::vector<Vec2>{
            {0, 0},
            {1, 0},
            {1, 1}
    });
    Points points(cloud.WithMorphTargets(targets));
    points.SetMorphWeight("Rise", 0.25f);
    Expect(
        points.GetMorphWeights()->Values().front() == 0.25f &&
            points.GetGeometry()->PointUvs().back().y_ == 1 && cloud.MorphTargets().empty(),
        "Named point edits changed shared data or lost texture coordinates");
}

/**
 * @brief Verify independent vertex copies across skinning, morphs and rigid rotations.
 */
void VerifyExpandedGeometry() {
    std::vector<Vertex>                vertices{{{0, 0, 0}}, {{1, 0, 0}}, {{1, 1, 0}}, {{0, 1, 0}}};
    std::vector<SkinVertex>            skin(vertices.size());
    std::vector<Geometry::SecondaryUv> uv(vertices.size());
    std::vector<Color>                 colors(vertices.size(), Color{1, 1, 1});
    MorphTarget                        target;
    target.name_     = "absolute";
    target.relative_ = false;
    /*
     * The last vertex is referenced twice and must keep the same animation
     * endpoint even after editing one of the two independent base positions.
     */
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        skin[i].joints_[0]  = float(i);
        skin[i].weights_[0] = 1;
        uv[i][2].x_         = float(i);
        colors[i].g_        = float(i) / 4;
        target.positions_.push_back({float(i), 2, 0});
        target.colors_.push_back({1, 1, 1, 1});
    }
    Geometry mesh{
        std::move(vertices),
        {0, 1, 3, 1, 2, 3},
        std::move(skin),
        {std::move(target)},
        std::move(uv),
        std::move(colors)
    };
    mesh.AddGroup(3, 3, 2);
    mesh.SetDrawRange(3, 3);
    mesh.user_data_ = 42;
    const auto flat = mesh.ToNonIndexed();
    Expect(
        flat->Indices().empty() && flat->Vertices().size() == 6 && flat->Groups().size() == 1 &&
            flat->Groups()[0].material_index_ == 2 && flat->GetDrawRange().first_ == 3 &&
            std::any_cast<int>(flat->user_data_) == 42,
        "Index expansion lost draw metadata");
    Expect(
        flat->SkinVertices()[5].joints_[0] == 3 && flat->SecondaryUvs()[2][2].x_ == 3 &&
            flat->Colors()[5].g_ == 0.75f && flat->MorphTargets()[0].colors_[2].g_ == 0.25f,
        "Index expansion permuted a secondary stream");
    flat->EditVertices()[2].position_.x_ = 1;
    flat->MarkNeedsUpdate();
    const auto& expression = flat->MorphTargets()[0];
    Expect(
        expression.positions_[2].x_ == 2 && expression.positions_[5].x_ == 3 &&
            mesh.Vertices()[3].position_.x_ == 0 && mesh.Indices().size() == 6,
        "An expanded corner aliased its source or lost absolute Morph rebasing");

    Geometry loop{
        PrimitiveTopology::LINE_LOOP,
        std::vector<Vertex>{{{0, 0, 0}}, {{1, 0, 0}}, {{0, 1, 0}}},
        std::vector<std::uint32_t>{          2,           0,           1}
    };
    const auto path = loop.ToNonIndexed();
    Expect(
        path->Vertices().size() == 3 && path->Vertices().front().position_.y_ == 1 &&
            path->Indices().size() == 4 && path->Indices().back() == 0,
        "Loop expansion added a second closing segment");

    const auto      plane        = Geometry::Plane()->ToNonIndexed();
    constexpr float kQuarterTurn = std::numbers::pi_v<float> * 0.5f;
    plane->RotateX(kQuarterTurn);
    Expect(plane->Vertices()[0].normal_.y_ < -0.999f, "X rotation lost the normal");
    plane->RotateZ(kQuarterTurn);
    Expect(plane->Vertices()[0].normal_.x_ > 0.999f, "Z rotation lost the normal");
    plane->RotateY(kQuarterTurn);
    Expect(plane->Vertices()[0].normal_.z_ < -0.999f, "Y rotation lost the normal");
}

/**
 * @brief Check that shared geometry, material and texture owners release after detaching meshes.
 */
void VerifySharedResourceLifetime() {
    Scene                         scene;
    std::weak_ptr<Mesh>           first;
    std::weak_ptr<Mesh>           last;
    std::weak_ptr<const Geometry> geometryLifetime;
    std::weak_ptr<MeshMaterial>   materialLifetime;
    std::weak_ptr<const Texture>  textureLifetime;
    {
        auto geometry = Geometry::Plane();
        auto texture  = std::make_shared<const Texture>(
            Image{
                 {1, 1},
                 {255, 255, 255, 255}
        },
            TextureColorSpace::SRGB);
        auto material       = std::make_shared<MeshMaterial>(MeshBasicMaterial{
                  {1, 1, 1, 1},
                  texture
        });
        auto a              = scene.CreateChild<Mesh>(geometry, material);
        auto b              = scene.CreateChild<Mesh>(geometry, material);
        material->color_.r_ = 0.25f;
        Expect(
            &a->GetMaterial() == material.get() && b->GetMaterial().color_.r_ == 0.25f,
            "Shared material edits did not reach both meshes");
        first            = a;
        last             = b;
        geometryLifetime = geometry;
        materialLifetime = material;
        textureLifetime  = texture;
    }
    const auto remove = [&](const std::weak_ptr<Mesh>& handle) {
        const auto mesh = handle.lock();
        Expect(mesh && scene.Remove(*mesh), "A scene-owned mesh could not be detached");
    };
    remove(first);
    Expect(
        first.expired() && !textureLifetime.expired() && !geometryLifetime.expired(),
        "Detaching a mesh released another mesh's assets or retained the detached node");
    scene.SetOverrideMaterial(materialLifetime.lock());
    remove(last);
    Expect(
        last.expired() && geometryLifetime.expired() && !materialLifetime.expired() &&
            !textureLifetime.expired(),
        "The shared Scene override lost its assets or retained a detached mesh");
    scene.ClearOverrideMaterial();
    Expect(
        materialLifetime.expired() && textureLifetime.expired(),
        "Clearing the last material owner left a reference cycle");
}

/**
 * @brief Exercise the View Tree when the caller releases its scene and camera handles.
 */
void VerifyViewLifetime() {
    ViewGroup root;
    auto      scene  = std::make_shared<Scene>();
    auto      camera = std::make_shared<PerspectiveCamera>();
    scene->CreateChild<Mesh>(Geometry::Box());
    camera->position_.z_ = 4;

    // Observe destruction without extending either lifetime for the test itself.
    const std::weak_ptr<Scene>             sceneLifetime  = scene;
    const std::weak_ptr<PerspectiveCamera> cameraLifetime = camera;
    auto&                                  view           = root.Add(SceneView{scene, camera});
    scene.reset();
    camera.reset();
    Expect(!sceneLifetime.expired(), "A retained SceneView lost its scene");
    Expect(!cameraLifetime.expired(), "A retained SceneView lost its camera");
    Expect(view.GetScene().Children().size() == 1, "The View lost the authored scene tree");
    Expect(view.Camera().position_.z_ == 4, "The View lost the authored camera");
    Expect(root.Remove(view), "Cannot remove the retained layer");
    Expect(sceneLifetime.expired(), "Removing the last View did not release its scene");
    Expect(cameraLifetime.expired(), "Removing the last View did not release its camera");
}

/**
 * @brief Check that both malformed input combinations fail before insertion.
 */
void VerifyMissingInput() {
    ViewGroup  root;
    const auto scene  = std::make_shared<Scene>();
    const auto camera = std::make_shared<PerspectiveCamera>();
    try {
        root.Add(SceneView{nullptr, camera});
        throw std::runtime_error("SceneView accepted an empty scene handle");
    } catch (const std::invalid_argument&) {
        Expect(root.Children().empty(), "An invalid View changed the composition tree");
    }
    try {
        root.Add(SceneView{scene, nullptr});
        throw std::runtime_error("SceneView accepted an empty camera handle");
    } catch (const std::invalid_argument&) {
        Expect(root.Children().empty(), "An invalid View changed the composition tree");
    }
}

/**
 * @brief Confirm stack-based callers still borrow the exact inputs they supplied.
 */
void VerifyBorrowedView() {
    Scene             scene;
    PerspectiveCamera camera;
    const SceneView   view{scene, camera};
    Expect(&view.GetScene() == &scene, "A borrowed View changed the supplied scene");
    Expect(&view.Camera() == &camera, "A borrowed View changed the supplied camera");
}

}  // namespace

/**
 * @brief Run the scene ownership checks without initializing a graphics backend.
 * @param argc Number of arguments including executable name.
 * @param argv Optional --raycast-bench for dense scene timing.
 * @return Zero when all checks pass, or one on the first failure.
 */
int main(int argc, const char* argv[]) {
    try {
        if (argc == 2 && std::string_view{argv[1]} == "--raycast-bench") {
            BenchmarkRaycaster();
            return 0;
        }
        VerifyChildLifetime();
        VerifyCameraFraming();
        VerifyHighQualityRendering();
        VerifyDomTrees();
        VerifyUserData();
        VerifyRaycaster();
        VerifyCameraDependentPicking();
        VerifyPickingChunkOrder();
        VerifyVersionedData();
        VerifyMeshEditing();
        VerifyRuntimeMorphTargets();
        VerifyMorphDrawOrder();
        VerifyGeometryAttributes();
        VerifyExpandedGeometry();
        VerifySharedResourceLifetime();
        VerifyViewLifetime();
        VerifyMissingInput();
        VerifyBorrowedView();
        std::cout << "Nerion scene API checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

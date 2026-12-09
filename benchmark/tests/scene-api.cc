/**
 * @file scene-api.cc
 * @brief Verify the public scene and View ownership paths without opening a GPU device.
 */

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/primitives.h"
#include "../../components/nerion/scene/group.h"
#include "../../components/nerion/scene/query/raycaster.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/renderable/reflector.h"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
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

    const Ray ray{{0, 0, 4}, {0, 0, -2}};
    const Box3 box{{-1, -1, -1}, {1, 1, 1}};
    const Sphere sphere{{0, 0, 0}, 1};
    const Plane surfacePlane{{0, 0, 2}, 0};
    const auto boxHit = ray.IntersectBox(box);
    const auto sphereHit = ray.IntersectSphere(sphere);
    const auto planeHit = ray.IntersectPlane(surfacePlane);
    Expect(box.ContainsPoint({0, 0, 0}) && sphere.ContainsPoint({0, 0, 0}) &&
               boxHit && boxHit->z_ == 1 && sphereHit && std::abs(sphereHit->z_ - 1) < 1e-5 &&
               planeHit && planeHit->z_ == 0 && ray.DistanceToPoint({2, 0, 0}) == 2,
           "Standalone ray should intersect box, sphere and plane at their visible faces");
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
 * @return Zero when all checks pass, or one on the first failure.
 */
int main() {
    try {
        VerifyChildLifetime();
        VerifyDomTrees();
        VerifyRaycaster();
        VerifyVersionedData();
        VerifyMeshEditing();
        VerifyGeometryAttributes();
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

/**
 * @file physics_tests.cc
 * @brief Headless Jolt simulation and scene-transform integration regressions.
 */

#include "nerion/physics/physics-world.h"
#include "nerion/scene/group.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/scene-bounds.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

/**
 * @brief End the test with the first failed physics invariant.
 * @param condition Condition the test requires to hold.
 * @param message Diagnostic text or message delivered by the underlying subsystem.
 */
void Expect(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Check a physical distance with a tolerance stated in world units.
 * @param a First input for the check or comparison.
 * @param b Second input for the check or comparison.
 * @param tolerance Maximum permitted numeric difference in the comparison.
 * @return True when the two values differ by at most the given tolerance.
 */
bool Near(float a, float b, float tolerance = 0.01f) {
    return std::abs(a - b) <= tolerance;
}

/**
 * @brief Check bounded fixed stepping, contact, motion, and world-to-parent publication.
 */
void TestFallAndContact() {
    using namespace XOS::Nerion;
    PhysicsWorld world{{.enabled_ = false}};
    const auto   floor  = std::make_shared<Group>();
    floor->position_.y_ = -0.5f;
    const auto ground   = world.AddBody(
        floor,
        Collider::Box({50, 1, 50}),
        {.motion_ = RigidBodyOptions::Motion::STATIC, .collision_group_ = 2});
    const auto parent    = std::make_shared<Group>();
    parent->position_.y_ = 1;
    parent->rotation_.y_ = 0.4f;
    parent->scale_.Set(1.25f, 1.25f, 1.25f);
    const auto sphere    = std::make_shared<Group>();
    sphere->position_.y_ = 2.4f;
    parent->Add(sphere);
    const auto body =
        world.AddBody(sphere, Collider::Sphere(0.5f), {.mass_ = 2, .collision_group_ = 4});
    Expect(Near(body->Position().y_, 4), "Incorrect initial world pose");
    Expect(
        !world.IsEnabled() && world.Step(1) == 0 && Near(body->Position().y_, 4),
        "A paused world must keep its bodies and poses");
    world.SetEnabled(true);
    Expect(world.IsEnabled(), "The world did not resume");
    Expect(world.Step(1.f / 240) == 0, "A fractional tick must not advance a full step");
    Expect(world.Step(10) <= 4, "The world must enforce its step limit");
    Expect(body->Position().y_ < 4, "Gravity did not move the body");
    for (unsigned frame = 0; frame < 180; ++frame) {
        world.Step(1.f / 60);
    }
    Expect(Near(body->Position().y_, 0.5f), "Sphere failed to settle on a static collider");
    Expect(
        Near(sphere->position_.y_, -0.4f),
        "World-space physics was not converted to parent coordinates");
    Expect(Near(sphere->scale_.x_, 1), "Physics changed the visual scale");
    const auto hit = world.Raycast({0, 3, 0}, {0, -3, 0}, 4);
    Expect(
        hit && hit->body_ == body && Near(hit->position_.y_, 1) && hit->normal_.y_ > 0.98f,
        "Raycast missed the sphere or returned an invalid hit");
    const auto groundHit = world.Raycast({0, 3, 0}, {0, -3, 0}, 2);
    Expect(
        groundHit && groundHit->body_ == ground && Near(groundHit->position_.y_, 0),
        "Raycast filter did not isolate the floor");
    body->ApplyImpulse({0, 6, 0});
    Expect(Near(body->LinearVelocity().y_, 3), "Impulse did not respect body mass");
    world.Step(1.f / 60);
    Expect(body->Position().y_ > 0.52f, "Impulse did not wake and move the object");
    sphere->position_.Set(0, 3, 0);
    world.SyncFromScene(*body);
    Expect(
        Near(body->Position().y_, 4.75f) && Near(body->LinearVelocity().y_, 0),
        "Teleport did not update the world pose and reset motion");
    Expect(world.RemoveBody(*body), "Registered handle could not be removed");
    Expect(!world.Raycast({0, 8, 0}, {0, 0, 0}, 4), "Removed collider is still queryable");
    Expect(!world.RemoveBody(*body), "Removing the same handle must be idempotent");
}

/**
 * @brief Confirm kinematic poses come from the host and retained handles detach safely on
 * teardown.
 */
void TestKinematicAndLifetime() {
    using namespace XOS::Nerion;
    const auto                 platform = std::make_shared<Group>();
    std::shared_ptr<RigidBody> handle;
    {
        PhysicsWorld world{{.gravity_ = {0, 0, 0}}};
        handle = world.AddBody(
            platform,
            Collider::Box({2, 0.2f, 2}),
            {.motion_ = RigidBodyOptions::Motion::KINEMATIC});
        platform->position_.x_ = 4;
        world.Step(1.f / 60);
        Expect(Near(handle->Position().x_, 4), "Kinematic body did not consume the scene pose");
        const auto hit = world.Raycast({4, 2, 0}, {4, -2, 0});
        Expect(
            hit && hit->body_ == handle && !world.Raycast({0, 2, 0}, {0, -2, 0}),
            "Kinematic motion did not update Jolt's broadphase");
    }
    Expect(
        handle->Node() == platform && Near(handle->Position().x_, 4),
        "Retained body could not be read after world destruction");
    bool rejected = false;
    try {
        handle->SetLinearVelocity({1, 0, 0});
    } catch (const std::logic_error&) {
        rejected = true;
    }
    Expect(rejected, "A detached handle accepted a solver mutation");
}

/**
 * @brief Keep the visual transform of a rotated mesh under a nonuniformly scaled parent.
 */
void TestAffinePose() {
    using namespace XOS::Nerion;
    PhysicsWorld world{{.gravity_ = {0, 0, 0}}};
    const auto   parent = std::make_shared<Group>();
    parent->scale_.Set(2, 1, 0.5f);
    parent->rotation_.y_ = 0.27f;
    const auto node      = std::make_shared<Mesh>(Geometry::Box());
    node->rotation_.Set(0.13f, 0.45f, 0.53f);
    node->position_.Set(0.2f, 1, -0.4f);
    parent->Add(node);
    const auto before = SceneBounds::From(*node);
    const auto body   = world.AddBody(node, Collider::Box({1, 1, 1}));
    world.Step(1.f / 60);
    const auto after = SceneBounds::From(*body->Node());
    Expect(
        before && after && Near(before->minimum_.x_, after->minimum_.x_, 1e-4f) &&
            Near(before->minimum_.y_, after->minimum_.y_, 1e-4f) &&
            Near(before->minimum_.z_, after->minimum_.z_, 1e-4f) &&
            Near(before->maximum_.x_, after->maximum_.x_, 1e-4f) &&
            Near(before->maximum_.y_, after->maximum_.y_, 1e-4f) &&
            Near(before->maximum_.z_, after->maximum_.z_, 1e-4f),
        "Publishing Jolt pose changed the inherited visual scale or shear");
}

/**
 * @brief Reconcile authored nodes, changes to collision data and Scene ownership.
 */
void TestAuthoredPhysics() {
    using namespace XOS::Nerion;
    PhysicsWorld world{{.gravity_ = {0, 0, 0}}};
    const auto   root = std::make_shared<Group>();
    const auto   node = std::make_shared<Group>();
    root->Add(node);
    const auto manual     = std::make_shared<Group>();
    manual->position_.z_  = 10;
    const auto manualBody = world.AddBody(manual, Collider::Box({1, 1, 1}));

    node->SetPhysics(Collider::Sphere(0.5f), {.mass_ = 2, .collision_group_ = 2});
    world.SyncScene(*root);
    const auto body = world.GetBody(*node);
    Expect(body && body->Node() == node, "Configured child did not acquire a body");
    const auto& borrowedNode = body->Node();
    body->ApplyImpulse({0, 4, 0});
    world.SyncScene(*root);
    Expect(
        world.GetBody(*node) == body && Near(body->LinearVelocity().y_, 2),
        "Synchronizing unchanged properties reset the body");

    node->SetPhysics(Collider::Sphere(1), {.mass_ = 4, .collision_group_ = 4});
    world.SyncScene(*root);
    Expect(
        world.GetBody(*node) == body && borrowedNode == node && Near(body->LinearVelocity().y_, 2),
        "Editing an authored body invalidated its handle or discarded motion");
    body->ApplyImpulse({0, 4, 0});
    Expect(Near(body->LinearVelocity().y_, 3), "The edited mass did not reach Jolt");
    const auto hit = world.Raycast({0, 4, 0}, {0, -4, 0}, 4);
    Expect(
        hit && hit->body_ == body && Near(hit->position_.y_, 1) &&
            !world.Raycast({0, 4, 0}, {0, -4, 0}, 2),
        "Shape or filter edit did not update the broadphase");

    bool invalid = false;
    try {
        node->SetPhysics(Collider::Sphere(2), {.mass_ = 0});
    } catch (const std::invalid_argument&) {
        invalid = true;
    }
    Expect(
        invalid && node->GetPhysics()->options_.mass_ == 4, "Invalid settings replaced valid data");
    node->ClearPhysics();
    world.SyncScene(*root);
    Expect(
        !world.GetBody(*node) && !world.Raycast({0, 4, 0}, {0, -4, 0}, 4),
        "Clearing authored properties left a body attached");

    node->SetPhysics(
        Collider::Capsule(0.3f, 0.7f), {.motion_ = RigidBodyOptions::Motion::KINEMATIC});
    world.SyncScene(*root);
    const auto kinematic = world.GetBody(*node);
    node->position_.x_   = 2;
    world.Step(1.f / 60);
    Expect(
        kinematic && kinematic != body && Near(kinematic->Position().x_, 2),
        "Reconfigured kinematic node did not follow the scene");
    Expect(root->Remove(*node), "Could not detach a configured child from the scene");
    world.SyncScene(*root);
    Expect(
        !world.GetBody(*node) && world.GetBody(*manual) == manualBody,
        "Tree synchronization did not respect scene ownership and manual bodies");
    world.SyncScene(node);
    Expect(world.GetBody(*node) != nullptr, "An owned root did not register its own physics");
    world.SyncScene(nullptr);
    Expect(
        !world.GetBody(*node) && world.GetBody(*manual) == manualBody,
        "Clearing authored bodies also changed manual registrations");
}

/**
 * @brief Exercise scene ownership, automatic edits, pause, and scene-to-scene reparenting.
 */
void TestScenePhysics() {
    using namespace XOS::Nerion;
    Scene first;
    Scene second;
    Expect(
        !first.GetPhysicsWorld() && first.StepPhysics(1.0f / 60) == 0,
        "A scene without physics unexpectedly stepped");
    auto&      firstWorld  = first.EnablePhysics({
              .gravity_ = {0, 0, 0}
    });
    auto&      secondWorld = second.EnablePhysics({
             .gravity_ = {0, -2, 0}
    });
    const auto branch      = std::make_shared<Group>();
    const auto mesh        = std::make_shared<Mesh>(Geometry::Box());
    branch->Add(mesh);
    first.Add(branch);
    mesh->SetPhysics(Collider::Box({1, 1, 1}), {.mass_ = 2});
    const auto body = first.GetPhysicsWorld()->GetBody(*mesh);
    Expect(
        body && !secondWorld.GetBody(*mesh), "The authored tree was not registered in its Scene");
    body->ApplyImpulse({0, 4, 0});
    mesh->SetPhysics(Collider::Box({1, 1, 1}), {.mass_ = 4});
    Expect(
        first.StepPhysics(1.0f / 60) == 1 && firstWorld.GetBody(*mesh) == body,
        "A Scene tick failed to apply a pending rigid-body edit");
    Expect(Near(body->LinearVelocity().y_, 2), "A body edit discarded its velocity");

    firstWorld.SetEnabled(false);
    const float oldY = mesh->position_.y_;
    Expect(
        first.StepPhysics(1) == 0 && Near(mesh->position_.y_, oldY),
        "Paused Scene physics moved the rendered object");
    firstWorld.SetEnabled(true);
    Expect(
        first.StepPhysics(1.0f / 60) == 1 && mesh->position_.y_ > oldY,
        "Resuming the Scene failed to publish its simulated transform");

    second.Add(branch);
    first.StepPhysics(0);
    const auto moved = second.GetPhysicsWorld()->GetBody(*mesh);
    Expect(
        !firstWorld.GetBody(*mesh) && moved && moved != body,
        "A reparented subtree retained its old Scene physics world");
    second.StepPhysics(1.0f / 60);
    Expect(moved->LinearVelocity().y_ < 0, "The new Scene's gravity did not reach the moved body");
    mesh->ClearPhysics();
    Expect(!second.GetPhysicsWorld()->GetBody(*mesh), "Clearing physics left a registered body");
    second.DisablePhysics();
    Expect(
        !second.GetPhysicsWorld() && second.StepPhysics(1) == 0,
        "Disabling Scene physics retained the solver");
}

/**
 * @brief Toggle individual elements without affecting siblings, children or saved properties.
 */
void TestParticipation() {
    using namespace XOS::Nerion;
    Scene      scene;
    const auto floor    = std::make_shared<Mesh>(Geometry::Box(12, 0.2f, 12));
    const auto box      = std::make_shared<Mesh>(Geometry::Box(2, 1, 1));
    const auto child    = std::make_shared<Group>();
    const auto other    = std::make_shared<Group>();
    floor->position_.y_ = -0.1f;
    box->position_.y_   = 3;
    box->scale_.x_      = 2;
    child->position_.x_ = 5;
    other->position_.Set(-4, 3, 0);
    box->Add(child);
    scene.Add(floor);
    scene.Add(box);
    scene.Add(other);
    Expect(!box->IsPhysicsEnabled() && !scene.IsPhysicsEnabled(), "Physics must be opt-in");
    box->SetPhysicsEnabled(false);
    Expect(!box->GetPhysics(), "Turning off an unconfigured element allocated a body");
    floor->SetStaticPhysics();
    box->SetPhysics({.mass_ = 2, .friction_ = 0.65f, .collision_group_ = 0x8000});
    other->SetPhysicsEnabled(true);
    child->SetStaticPhysics();
    scene.SetPhysicsEnabled(true);
    auto&      world    = *scene.GetPhysicsWorld();
    const auto original = world.GetBody(*box);
    const auto sibling  = world.GetBody(*other);
    const auto nested   = world.GetBody(*child);
    Expect(original && sibling && nested && world.GetBody(*floor), "Missing automatic body");
    const auto hit = world.Raycast({1.9f, 5, 0}, {1.9f, 0, 0}, 0x8000);
    Expect(
        hit && hit->body_ == original && Near(hit->position_.y_, 3.5f),
        "Fitted body ignored mesh size, scale or high group bits");
    Expect(
        !world.Raycast({3, 5, 0}, {3, 0, 0}, 0x8000),
        "Automatic box incorrectly included descendant geometry");
    box->SetPhysicsEnabled(false);
    scene.StepPhysics(1.f / 30);
    Expect(
        !world.GetBody(*box) && !world.Raycast({0, 5, 0}, {0, 0, 0}, 0x8000),
        "Disabled element is still collidable");
    Expect(
        !box->IsPhysicsEnabled() && box->GetPhysics()->options_.friction_ == 0.65f &&
            Near(box->position_.y_, 3) && world.GetBody(*child) == nested &&
            world.GetBody(*other) == sibling && sibling->LinearVelocity().y_ < 0,
        "Toggling one element changed its properties or another body's simulation");

    box->position_.y_ = 5;
    box->SetPhysicsEnabled(true);
    const auto restored = scene.GetPhysicsWorld()->GetBody(*box);
    Expect(
        restored && restored != original && Near(restored->Position().y_, 5),
        "Re-enabling must use the edited pose");
    restored->ApplyImpulse({0, 4, 0});
    scene.SetPhysicsEnabled(false);
    Expect(
        !scene.IsPhysicsEnabled() && !scene.StepPhysics(1) &&
            Near(restored->LinearVelocity().y_, 2),
        "Scene pause discarded mass or motion");
    scene.SetPhysicsEnabled(true);
    Expect(
        scene.IsPhysicsEnabled() && scene.GetPhysicsWorld() == &world &&
            scene.StepPhysics(1.f / 60) == 1 && restored->Position().y_ > 5,
        "Resuming replaced the world or failed to advance motion");
    box->ClearPhysics();
    Expect(!box->GetPhysics() && !box->IsPhysicsEnabled(), "Clear retained settings");
}

/**
 * @brief Check mutually filtered contacts, one-sided ray queries and fractional steps.
 */
void TestMasks() {
    using namespace XOS::Nerion;
    PhysicsWorld world;
    const auto   wall = world.AddBody(
        std::make_shared<Group>(),
        Collider::Box({10, 1, 10}),
        {.motion_          = RigidBodyOptions::Motion::STATIC,
           .collision_group_ = 0x8000,
           .collision_mask_  = 2});
    const auto node    = std::make_shared<Group>();
    node->position_.y_ = 2;
    const auto body    = world.AddBody(node, Collider::Sphere(0.3f), {.collision_group_ = 1});
    Expect(world.Step(1.f / 120) == 0 && world.Step(1.f / 120) == 1, "Lost fractional tick");
    for (int i = 0; i < 60; ++i) {
        world.Step(1.f / 60);
    }
    const auto hit = world.Raycast({0, 4, 0}, {0, -4, 0}, 0x8000);
    Expect(
        body->Position().y_ < -1 && hit && hit->body_ == wall,
        "Contact mask must reject this body without hiding the wall from raycasts");
}

/**
 * @brief Check that a fast scene body is swept against a wall and that damping reaches Jolt.
 */
void TestContinuousCollision() {
    using namespace XOS::Nerion;
    const auto travel = [](bool ccd) {
        Scene      scene;
        const auto wall = std::make_shared<Group>();
        wall->SetPhysics(
            Collider::Box({0.20f, 8, 8}), {.motion_ = RigidBodyOptions::Motion::STATIC});
        scene.Add(wall);
        const auto ball    = std::make_shared<Group>();
        ball->position_.x_ = -4;
        ball->SetPhysics(
            Collider::Sphere(0.3f),
            {.ccd_motion_threshold_    = ccd ? 0.1f : 0.0f,
             .ccd_swept_sphere_radius_ = ccd ? 0.28f : 0.0f});
        scene.Add(ball);
        const auto body = scene
                              .EnablePhysics({
                                  .gravity_ = {0, 0, 0}
        })
                              .GetBody(*ball);
        body->SetLinearVelocity({600, 0, 0});
        scene.StepPhysics(1.0f / 60);
        return body->Position().x_;
    };
    Expect(travel(false) > 1, "The collision fixture did not cross the wall in one discrete step");
    Expect(travel(true) < -0.2f, "A continuous collider tunneled through the wall");

    Scene      scene;
    const auto node = std::make_shared<Group>();
    node->SetPhysics(Collider::Sphere(0.5f), {.linear_damping_ = 0.8f});
    scene.Add(node);
    auto&      world = scene.EnablePhysics({
             .gravity_ = {0, 0, 0}
    });
    const auto body  = world.GetBody(*node);
    body->SetLinearVelocity({10, 0, 0});
    for (int frame = 0; frame < 60; ++frame) {
        scene.StepPhysics(1.0f / 60);
    }
    Expect(
        body->LinearVelocity().x_ < 3 && body->LinearVelocity().x_ > 1,
        "Scene-authored damping did not reach Jolt");
}

}  // namespace

/**
 * @brief Runs the regression tests and reports any failed assertion.
 * @return Zero when the run completes successfully, or a nonzero exit status on failure.
 */
int main() {
    try {
        TestFallAndContact();
        TestKinematicAndLifetime();
        TestAffinePose();
        TestAuthoredPhysics();
        TestScenePhysics();
        TestParticipation();
        TestMasks();
        TestContinuousCollision();
        std::cout << "Jolt gravity, collision, fixed stepping, raycast, and scene sync passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

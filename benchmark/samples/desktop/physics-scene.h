/**
 * @file physics-scene.h
 * @brief A native sample showing Bullet bodies through any rendering backend.
 */

#ifndef NXR_SAMPLES_DESKTOP_PHYSICS_SCENE_H
#define NXR_SAMPLES_DESKTOP_PHYSICS_SCENE_H

#include "nerion/physics/physics-world.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/light/directional.h"

#include <array>

namespace XOS::Nerion::sample {

/**
 * @brief Add a floor and falling boxes and return the arena camera.
 */
[[nodiscard]] inline PerspectiveCamera ConfigurePhysicsScene(Scene& scene) {
    const auto addBox = [&](Vec3 size, Vec3 position, Color color) {
        MeshStandardMaterial surface;
        surface.color_     = color;
        surface.roughness_ = 0.42f;
        surface.metalness_ = 0.18f;
        auto box       = std::make_shared<Mesh>(Geometry::Box(size.x_, size.y_, size.z_), surface);
        box->position_ = position;
        box->cast_shadow_ = box->receive_shadow_ = true;
        scene.Add(box);
        return box;
    };

    const Vec3 floorSize{12, 0.4f, 10};
    const auto floor = addBox(floorSize, {0, -0.2f, 0}, {0.23f, 0.28f, 0.35f, 1});
    floor->SetPhysics(
        Collider::Box(floorSize), {.motion_ = RigidBodyOptions::Motion::STATIC, .friction_ = 0.8f});

    constexpr std::array colors{
        Color{0.96f, 0.48f, 0.17f, 1},
        Color{0.24f, 0.64f, 0.91f, 1},
        Color{0.93f, 0.23f, 0.31f, 1},
        Color{0.32f, 0.83f, 0.62f, 1}
    };
    const Vec3                           size{0.72f, 0.72f, 0.72f};
    std::array<std::shared_ptr<Mesh>, 8> boxes;
    for (int index = 0; index < static_cast<int>(boxes.size()); ++index) {
        const Vec3 position{
            (index % 4 - 1.5f) * 0.65f, 2.8f + 0.64f * index, (index % 3 - 1) * 0.55f};
        const auto box = addBox(size, position, colors[index % colors.size()]);
        box->rotation_.Set(0.07f * index, 0.28f * index, 0.11f * index);
        box->SetPhysics(
            Collider::Box(size), {.mass_ = 1, .friction_ = 0.6f, .restitution_ = 0.22f});
        boxes[index] = box;
    }
    auto& physics = scene.EnablePhysics();
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        physics.GetBody(*boxes[index])->SetLinearVelocity({0.35f - 0.09f * index, 0, 0});
    }

    scene.environment_     = Environment::Studio();
    scene.shadows_enabled_ = true;
    const auto light       = std::make_shared<DirectionalLight>(Color{1, 0.88f, 0.74f, 1}, 2.5f);
    light->position_.Set(3, 6, 4);
    light->cast_shadow_         = true;
    light->shadow_extent_       = 7;
    light->shadow_source_angle_ = 0.06f;
    scene.Add(light);

    PerspectiveCamera camera{39, 0.1f, 60};
    camera.position_.Set(7.8f, 5.4f, 12.2f);
    camera.LookAt(0, 2.1f, 0);
    return camera;
}

}  // namespace XOS::Nerion::sample
#endif

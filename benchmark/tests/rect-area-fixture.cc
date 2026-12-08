/**
 * @file rect-area-fixture.cc
 * @brief Validates one-sided rectangular emission and the coated and uncoated PBR responses.
 */

#include "rect-area-fixture.h"

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/group.h"
#include "../../components/nerion/scene/light/point.h"
#include "../../components/nerion/scene/light/rect-area.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::test {

/**
 * @brief Capture two nonparallel emitters on material samples and test their visibility rules.
 * @param renderer Backend under test.
 * @return The rect-only frame used for the stock WebGL comparison.
 */
Image CaptureRectAreaLights(Isolated& renderer) {
    constexpr PixelSize kSize{384, 156};
    Scene               scene;
    scene.SetMsaaSamples(1);
    const auto background = std::make_shared<Mesh>(
        Geometry::Plane(7, 3),
        MeshBasicMaterial{
            {16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1}
    });
    background->position_.z_ = -0.5f;
    scene.Add(background);

    // The neighboring planes separate the matte, polished, clearcoat and classic responses.
    const auto           panel = Geometry::Plane(1.4f, 1.78f);
    MeshStandardMaterial matte;
    matte.color_     = {0.61f, 0.34f, 0.18f, 1};
    matte.roughness_ = 0.73f;
    MeshStandardMaterial polished;
    polished.color_     = {0.58f, 0.73f, 0.83f, 1};
    polished.metalness_ = 1;
    polished.roughness_ = 0.15f;
    MeshStandardMaterial coated;
    coated.color_               = {0.27f, 0.50f, 0.64f, 1};
    coated.roughness_           = 0.49f;
    coated.clearcoat_           = 0.87f;
    coated.clearcoat_roughness_ = 0.14f;
    MeshPhongMaterial phong;
    phong.color_ = {0.67f, 0.48f, 0.25f, 1};
    const std::array<MeshMaterial, 4> materials{matte, polished, coated, phong};
    constexpr std::array              kAngles{0.11f, -0.14f, 0.16f, -0.06f};
    for (std::size_t i = 0; i < materials.size(); ++i) {
        const auto card    = std::make_shared<Mesh>(panel, materials[i]);
        card->position_.x_ = -2.4f + 1.6f * float(i);
        card->rotation_.y_ = kAngles[i];
        scene.Add(card);
    }

    // The cool fill inherits the orientation and position of its parent.
    const auto key = std::make_shared<RectAreaLight>(Color{1, 0.62f, 0.37f, 1}, 2.6f, 2.3f, 0.7f);
    key->position_.Set(-1.3f, 0.75f, 2.1f);
    key->LookAt(-0.6f, 0.1f, 0);
    const auto mount    = std::make_shared<Group>();
    mount->rotation_.z_ = 0.26f;
    const auto fill = std::make_shared<RectAreaLight>(Color{0.36f, 0.62f, 1, 1}, 1.6f, 0.7f, 1.5f);
    fill->position_.Set(1.4f, -0.45f, 1.5f);
    fill->LookAt(0.4f, 0, 0);
    mount->Add(fill);
    scene.Add(key);
    scene.Add(mount);
    OrthographicCamera camera{-3.2f, 3.2f, 1.3f, -1.3f, 0.1f, 20};
    camera.position_.z_ = 5;
    const SceneView view{scene, camera};
    const auto      capture   = [&] { return renderer.RenderToImage(view, kSize); };
    const auto      reference = capture();

    // Add the rear-emission test after recording the frame shared with Three.js.
    const auto rear = std::make_shared<RectAreaLight>(Color{1, 0, 0, 1}, 64, 4, 3);
    rear->position_.Set(0, 0.2f, 1.5f);
    rear->rotation_.y_     = std::numbers::pi_v<float>;
    rear->cast_shadow_     = true;
    scene.shadows_enabled_ = true;
    scene.Add(rear);

    if (capture().pixels_ != reference.pixels_) {
        throw std::runtime_error("A rectangle illuminated a receiver behind its emitting face");
    }
    scene.Remove(*rear);
    scene.shadows_enabled_ = false;

    // Verify dimensions and layer membership with no other state change.
    key->width_ = 0.5f;
    if (capture().pixels_ == reference.pixels_) {
        throw std::runtime_error("Changing the width did not change the emitted footprint");
    }
    key->width_ = 2.3f;
    key->layers_.Set(4);
    fill->visible_  = false;
    const auto dark = capture();
    key->visible_   = false;
    if (capture().pixels_ != dark.pixels_ || dark.pixels_ == reference.pixels_) {
        throw std::runtime_error("Rectangular lights did not respect camera layer membership");
    }

    // Punctual sources still illuminate classic materials when rectangle slots are populated.
    key->visible_ = true;
    key->layers_.Set(0);
    fill->visible_   = true;
    const auto point = std::make_shared<PointLight>(Color{1, 1, 1, 1}, 2, 0, 0);
    point->position_.Set(2.4f, 0, 2);
    scene.Add(point);
    const auto     mixed         = capture();
    constexpr auto kClassicPixel = (78 * kSize.width_ + 336) * 4;
    if (reference.pixels_[kClassicPixel] != dark.pixels_[kClassicPixel] ||
        mixed.pixels_[kClassicPixel] <= reference.pixels_[kClassicPixel]) {
        throw std::runtime_error("Rectangle and punctual lights did not preserve material support");
    }

    key->SetPower(14);
    if (std::abs(key->Power() - 14) > 1e-5f) {
        throw std::runtime_error("Rectangular-light luminance did not round-trip through power");
    }
    return reference;
}

}  // namespace XOS::Nerion::test

/**
 * @file light-tests.cc
 * @brief Compare physical illumination and isolated guide coverage on a selected graphics backend.
 */
#include "components/nerion/isolated.h"
#include "app/sr3d/components/module/dashboard/reference-material.h"
#include "components/nerion/scene/primitive/plane.h"
#include "app/sr3d/components/module/dashboard/light-motion.h"
#include "app/sr3d/components/module/dashboard/light-source.h"
#include "components/nerion/renderable/light-environment.h"
#include "components/nerion/renderable/light-gizmo.h"
#include "components/nerion/renderable/transformer.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/camera/perspective.h"
#include "components/nerion/scene/light/ambient.h"
#include "components/nerion/scene/ibl/environment.h"
#include <array>
#include <numbers>
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/primitive/sphere.h"
#include "components/nerion/scene/scene.h"
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::Nerion;
constexpr PixelSize kSize{320, 320};

/** @brief Refuse unsupported names so a missing backend cannot pass by falling back. */
Backend Parse(std::string_view name) {
    if (name == "metal") {
        return Backend::METAL;
    }
    if (name == "vulkan") {
        return Backend::VULKAN;
    }
    if (name == "gles") {
        return Backend::GLES;
    }
    if (name == "d3d12") {
        return Backend::D3D12;
    }
    throw std::invalid_argument("Expected metal, vulkan, gles or d3d12");
}

/** @brief Count nonempty pixels in a transparent, isolated guide pass. */
int Coverage(const Image& image) {
    int count = 0;
    for (std::size_t i = 3; i < image.pixels_.size(); i += 4) {
        count += image.pixels_[i] > 32;
    }
    return count;
}

/**
 * @brief Exercise the same projected positions used for drawing, picking and editing.
 * @param guide Active emitter overlay.
 * @param view Perspective or orthographic projection.
 * @param kind Source type in this fixture.
 */
void CheckGrips(
    const LightGizmo&             guide,
    const Detail::CameraViewport& view,
    LightSource::Kind             kind) {
    using XOS::Sr3d::Detail::Lamp;
    using XOS::Sr3d::Detail::LightMotion;
    using Role = LightGrip::Kind;
    Lamp lamp;
    lamp.kind_        = static_cast<Lamp::Kind>(kind);
    lamp.distance_    = 1.6f;
    lamp.elevation_   = 90;
    const auto layout = guide.Layout(view);
    if (!layout || !guide.Hit(view, {160, 160}) || guide.PickGrip(view, {160, 160})) {
        throw std::runtime_error("Light body mixed position and property grips");
    }
    namespace Units    = XOS::Sr3d::Detail::LightUnits;
    const auto  center = layout->center_;
    LightMotion move{
        lamp, {Role::POSITION, center},
         center
    };

    // A symbol remains selection-only even when a capture supplies a valid camera basis.
    move.CapturePlane(view);
    if (move.Evaluate(center + glm::vec2{20, 10}) != lamp ||
        move.Evaluate(center + glm::vec2{2, 1}) != lamp) {
        throw std::runtime_error("Dragging the light symbol translated an emitter");
    }
    if (kind == LightSource::Kind::SPOT || kind == LightSource::Kind::AREA) {
        const auto  box    = guide.WorldBounds();
        const float extent = kind == LightSource::Kind::SPOT ? 1.6f * std::tan(.6f) : .6f;
        if (std::abs(box[0].x + extent) > .001f || std::abs(box[1].x - extent) > .001f ||
            box[0].z > .001f || box[1].z < 1.599f) {
            throw std::runtime_error("Framing lost part of the selected light");
        }
        // Sample the drawn rim between two markers, not their easier circular hit targets.
        const bool  spot  = kind == LightSource::Kind::SPOT;
        const float depth = view.pose_.eye_.z_ - (spot ? 0.f : 1.6f);
        const auto  scale = (view.orthographic_ ? 1.f : view.near_ / depth) * view.size_.x_ /
                           (view.bounds_[1] - view.bounds_[0]);
        const float diag = 1.6f * std::tan(.6f) / std::sqrt(2.f);
        const auto  rim  = guide.PickBoundary(
            view, {160 + scale * (spot ? diag : .6f), 160 + scale * (spot ? diag : .22f)});
        if (!rim || rim->kind_ != (spot ? Role::CONE : Role::WIDTH) ||
            guide.PickBoundary(view, {160, 160})) {
            throw std::runtime_error("Continuous aperture hit testing diverged from projection");
        }
    }
    if (kind == LightSource::Kind::SPOT) {
        auto narrow   = lamp;
        narrow.angle_ = 1;
        LightMotion proxy{
            narrow, {Role::CONE, center, {90, 0}, 0, true},
             center
        };
        if (proxy.Evaluate(center + glm::vec2{40, 0}).angle_ != 11) {
            throw std::runtime_error("Collapsed cone could not be reopened");
        }
    }
    std::array<bool, 5> seen{};
    for (const auto& grip : layout->grips_) {
        if (!grip) {
            continue;
        }
        const auto point  = grip->center_;
        const auto picked = guide.PickGrip(view, {point.x, point.y});
        if (!picked || picked->kind_ != grip->kind_) {
            throw std::runtime_error("Light handle did not match its painted position");
        }
        seen[static_cast<int>(picked->kind_)] = true;
        LightMotion motion{lamp, *picked, point};
        if (picked->kind_ == Role::AIM) {
            motion.CapturePlane(view);
            const auto aimed = motion.Evaluate(point + glm::vec2{23.f, -10.f});
            const auto from  = Units::Source(lamp).position_;
            const auto to    = Units::Source(aimed).position_;
            if (aimed.target_ == lamp.target_ || aimed.Reference() != lamp.Reference() ||
                std::hypot(from.x_ - to.x_, from.y_ - to.y_, from.z_ - to.z_) > .0001f ||
                motion.Aim({from.x_, from.y_, from.z_}) != lamp || motion.Evaluate(point) != lamp) {
                throw std::runtime_error("Retargeting moved the emitter or changed calibration");
            }
            continue;
        }
        const auto delta   = picked->kind_ == Role::ENERGY ? glm::vec2{32, 0} : .5f * picked->axis_;
        const auto changed = motion.Evaluate(point + delta);
        if (changed == lamp || motion.Evaluate(point) != lamp ||
            changed.Reference() != lamp.Reference() || changed.distance_ != lamp.distance_ ||
            changed.azimuth_ != lamp.azimuth_ || changed.elevation_ != lamp.elevation_) {
            throw std::runtime_error("Light drag lost its starting pose or calibration");
        }
    }
    if (seen != std::array{
                    true,
                    kind == LightSource::Kind::SPOT,
                    kind == LightSource::Kind::AREA,
                    kind == LightSource::Kind::AREA,
                    kind != LightSource::Kind::POINT}) {
        throw std::runtime_error("Light type exposed the wrong set of grips");
    }
}

/**
 * @brief Verify that a native screen-plane translation preserves the aim, output and undo pose.
 * @param camera Perspective or parallel test camera.
 */
void CheckTranslation(const Camera& camera) {
    using XOS::Sr3d::Detail::Lamp;
    namespace Units = XOS::Sr3d::Detail::LightUnits;
    Lamp lamp;
    lamp.elevation_  = 90;
    lamp.distance_   = 1.6f;
    const auto pivot = std::make_shared<Group>();
    pivot->position_ = Units::Source(lamp).position_;
    Transformer control;
    control.Attach(pivot, LightGizmo::kSymbolRadius + 1);
    control.SetSize(100);
    control.SetMode(Transformer::Mode::TRANSLATE);
    if (control.Pick(camera, kSize, {168, 160}) != ControlHandle::NONE ||
        control.Pick(camera, kSize, {218, 160}) != ControlHandle::MOVE_X ||
        Units::Translated(lamp, pivot->position_) != lamp || Units::Translated(lamp, {}) != lamp ||
        !control.PointerDown(camera, kSize, {239.2f, 80.8f}) ||
        !control.PointerMove(camera, kSize, {267.5f, 92.8f})) {
        throw std::runtime_error("Could not translate a lamp with the screen handle");
    }
    const auto p = pivot->position_;
    for (const auto kind : {Lamp::POINT, Lamp::SPOT, Lamp::DIRECTIONAL, Lamp::AREA}) {
        lamp.kind_        = kind;
        const auto moved  = Units::Translated(lamp, p);
        const auto actual = Units::Source(moved).position_;
        if (moved == lamp || moved.Reference() != lamp.Reference() ||
            moved.target_ != lamp.target_ ||
            std::hypot(actual.x_ - p.x_, actual.y_ - p.y_, actual.z_ - p.z_) > .0001f) {
            throw std::runtime_error("Transformer and physical light diverged");
        }
    }
    if (!control.Cancel() || Units::Translated(lamp, pivot->position_) != lamp ||
        !control.PointerDown(camera, kSize, {239.2f, 80.8f}) ||
        !control.PointerMove(camera, kSize, {267.5f, 92.8f}) || !control.PointerUp() ||
        Units::Translated(lamp, pivot->position_) != Units::Translated(lamp, p)) {
        throw std::runtime_error("Lamp release or cancellation lost its pose");
    }
}

/**
 * @brief Verify beam polarity, projection and position for selected and idle symbols.
 * @param view Full camera viewport.
 */
void CheckHeading(const Detail::CameraViewport& view) {
    using Facing = LightLayout::Facing;
    using Kind   = LightSource::Kind;
    for (const auto kind : {Kind::SPOT, Kind::DIRECTIONAL, Kind::AREA}) {
        LightSource source;
        source.kind_     = kind;
        source.position_ = {0, 0, 1.6f};
        for (const float sign : {-1.f, 1.f}) {
            source.target_ = {sign, sign, 0};
            LightGizmo side(source);
            const auto idle   = side.Layout(view);
            side.selected_    = true;
            const auto active = side.Layout(view);
            if (!idle || !active || idle->facing_ != Facing::SIDE ||
                idle->direction_.x * sign < .7f || idle->direction_.y * sign > -.7f ||
                idle->direction_ != active->direction_ || idle->center_ != active->center_) {
                throw std::runtime_error("Light symbol points away from its projected beam");
            }
            source.target_   = {0, 0, 1.6f + sign};
            const auto axial = LightGizmo(source).Layout(view);
            if (!axial || axial->facing_ != (sign > 0 ? Facing::TOWARD : Facing::AWAY)) {
                throw std::runtime_error("End-on beam polarity was lost");
            }
        }
    }
}

/**
 * @brief Verify the editor's lighting overrides never darken the original reference pixels.
 * @param renderer Active backend.
 * @param camera Perspective or orthographic camera facing the XY plane.
 */
void CheckReference(Isolated& renderer, const Camera& camera) {
    Scene scene;
    const Image original{{1, 1}, {128, 96, 192, 255}};
    const auto image = std::make_shared<Texture>(original, TextureColorSpace::SRGB);
    const auto guide = XOS::Sr3d::Detail::ReferenceMaterial(image);
    scene.background_ = Color{0, 0, 0, 1};
    const auto root = scene.CreateChild<Group>();
    root->CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 1), MeshMaterial(guide));
    scene.SetOverrideMaterial(MeshMaterial(MeshStandardMaterial{}));
    const auto result = renderer.RenderToImage(SceneView(scene, camera), kSize);
    const auto center = 4 * (kSize.width_ * (kSize.height_ / 2) + kSize.width_ / 2);
    for (int c = 0; c < 4; ++c) {
        if (std::abs(int(result.pixels_[center + c]) - original.pixels_[c]) > 2) {
            throw std::runtime_error(
                "Unexpected reference value " + std::to_string(result.pixels_[center + c]) +
                " vs " + std::to_string(original.pixels_[c]));
        }
    }
    root->SetOpacity(.3f);
    const auto faded = renderer.RenderToImage(SceneView(scene, camera), kSize);
    root->SetOpacity(0.f);
    const auto hidden = renderer.RenderToImage(SceneView(scene, camera), kSize);
    for (int c = 0; c < 3; ++c) {
        const int value = faded.pixels_[center + c];
        if (value <= 0 || value >= original.pixels_[c] || hidden.pixels_[center + c] > 2) {
            throw std::runtime_error(
                "Guide did not honor group opacity: " + std::to_string(value) + " at 30%, " +
                std::to_string(hidden.pixels_[center + c]) + " at 0%");
        }
    }
}

/** @brief Check actual color, range, guide visibility and camera hit testing. */
void Exercise(Isolated& renderer, const Camera& camera, const char* folder) {
    Scene scene;
    Scene overlay;
    overlay.guide_depth_ = true;
    overlay.background_  = Color{0, 0, 0, 0};
    renderer.SetClearColor({0, 0, 0, 0});
    MeshStandardMaterial material;
    material.roughness_ = .55f;
    material.color_     = {.65f, .65f, .65f, 1};
    auto geometry       = std::make_shared<SphereGeometry>(.6f, 64, 32);
    scene.CreateChild<Mesh>(geometry, material);
    const SceneView view{scene, camera};
    const SceneView guides{overlay, camera};
    constexpr int   center = 4 * (160 * 320 + 160);
    const auto      sample = [&] { return renderer.RenderToImage(view, kSize); };
    const auto      dark   = sample();
    if (dark.pixels_[center] > 1 || dark.pixels_[center + 3] < 250) {
        throw std::runtime_error("Unexpected light in dark scene");
    }
    const Detail::CameraViewport lens{
        camera, 1, {320, 320}
    };
    CheckTranslation(camera);
    CheckHeading(lens);
    for (auto kind :
         {LightSource::Kind::POINT,
          LightSource::Kind::SPOT,
          LightSource::Kind::DIRECTIONAL,
          LightSource::Kind::AREA}) {
        LightSource source;
        source.kind_      = kind;
        source.position_  = {0, 0, 1.6f};
        source.width_     = 1.2f;
        source.height_    = .8f;
        source.color_     = {1, .14f, .04f, 1};
        source.intensity_ = 1.25f;
        const auto guide  = overlay.CreateChild<LightGizmo>(source);
        scene.Add(guide->Emitter());
        const auto lit     = sample();
        const auto emitter = guide->Emitter();
        guide->SetRadiance({.02f, .14f, 1, 1}, source.intensity_);
        const auto cool = sample();
        if (cool.pixels_[center + 2] < cool.pixels_[center] + 12 || guide->Emitter() != emitter) {
            throw std::runtime_error("Live tint failed or replaced the emitter");
        }
        guide->SetRadiance(source.color_, 0);
        if (sample().pixels_ != dark.pixels_) {
            throw std::runtime_error("Zero strength still lit the mesh");
        }
        guide->SetRadiance(source.color_, source.intensity_);
        if (lit.pixels_[center] < 32 || lit.pixels_[center] < lit.pixels_[center + 2] + 12) {
            throw std::runtime_error("Light lost its energy or tint");
        }
        if (!guide->Hit(lens, {160, 160}) || guide->Hit(lens, {185, 160})) {
            throw std::runtime_error("Light hit area diverged from its guide");
        }
        const int symbol = Coverage(renderer.RenderToImage(guides, kSize));
        if (symbol < 25 || symbol > 600) {
            throw std::runtime_error("Invalid symbol coverage");
        }
        if (guide->PickGrip(lens, {160, 160})) {
            throw std::runtime_error("Inactive light intercepted a handle drag");
        }
        guide->selected_ = true;
        CheckGrips(*guide, lens, kind);
        const int selected = Coverage(renderer.RenderToImage(guides, kSize));
        if (kind != LightSource::Kind::POINT && selected <= symbol) {
            throw std::runtime_error("Missing aiming guide");
        }
        ViewGroup stack;
        stack.Add(SceneView(scene, camera));
        stack.Add(SceneView(overlay, camera));
        const auto result = renderer.RenderToImage(stack, kSize);
        if (Coverage(result) < 1000 || result.pixels_ == lit.pixels_) {
            throw std::runtime_error("Overlay composition lost the model or helper");
        }
        if (folder) {
            renderer.SavePng(
                stack,
                std::filesystem::path(folder) /
                    (std::string(camera.IsOrthographic() ? "ortho-" : "perspective-") +
                     std::to_string(int(kind)) + ".png"));
        }
        guide->visible_ = false;
        if (guide->PickGrip(lens, {160, 160}) || guide->Hit(lens, {160, 160}) ||
            Coverage(renderer.RenderToImage(guides, kSize)) || sample().pixels_ != lit.pixels_) {
            throw std::runtime_error("Guide visibility affected the lighting pass");
        }
        guide->Emitter()->visible_ = false;
        if (sample().pixels_ != dark.pixels_) {
            throw std::runtime_error("Hidden emitter still lit");
        }
        scene.Remove(*guide->Emitter());
        overlay.Remove(*guide);
        if (kind != LightSource::Kind::POINT) {
            // A visually static icon can pass orientation math while ignoring its paint matrix.
            auto oblique           = source;
            oblique.target_        = {1, .5f, 0};
            const auto right       = overlay.CreateChild<LightGizmo>(oblique);
            const auto facingRight = renderer.RenderToImage(guides, kSize);
            overlay.Remove(*right);
            oblique.target_ = {-1, -.5f, 0};
            const auto left = overlay.CreateChild<LightGizmo>(oblique);
            if (facingRight.pixels_ == renderer.RenderToImage(guides, kSize).pixels_) {
                throw std::runtime_error("Changing the beam did not rotate its symbol");
            }
            const auto pivot   = std::make_shared<Group>();
            pivot->position_   = source.position_;
            const auto control = overlay.CreateChild<Transformer>();
            control->Attach(pivot, LightGizmo::kSymbolRadius + 1)
                .SetMode(Transformer::Mode::TRANSLATE);
            left->selected_           = true;
            left->translation_radius_ = 100;
            const auto layout         = left->Layout(lens);
            if (!layout || !layout->grips_[0]) {
                throw std::runtime_error("Missing energy grip");
            }
            for (const auto& grip : layout->grips_) {
                if (grip && control->Pick(camera, kSize, {grip->center_.x, grip->center_.y}) !=
                                ControlHandle::NONE) {
                    throw std::runtime_error("Property grip overlaps a translation handle");
                }
            }
            scene.Add(left->Emitter());
            ViewGroup translated;
            translated.Add(SceneView(scene, camera));
            translated.Add(SceneView(overlay, camera));
            if (renderer.RenderToImage(translated, kSize).pixels_ == result.pixels_) {
                throw std::runtime_error("Oblique light produced a stale overlay");
            }
            if (folder) {
                renderer.SavePng(
                    translated,
                    std::filesystem::path(folder) /
                        (std::string(camera.IsOrthographic() ? "parallel-" : "oblique-") +
                         std::to_string(int(kind)) + ".png"));
            }
            scene.Remove(*left->Emitter());
            overlay.Remove(*control);
            overlay.Remove(*left);
        }
        if (kind == LightSource::Kind::AREA) {
            for (bool narrow : {true, false}) {
                auto small = source;
                if (narrow) {
                    small.width_ *= .25f;
                } else {
                    small.height_ *= .25f;
                }
                LightGizmo resized(small);
                scene.Add(resized.Emitter());
                const auto dimmer = sample();
                scene.Remove(*resized.Emitter());
                if (dimmer.pixels_[center] >= lit.pixels_[center] - 3) {
                    throw std::runtime_error("Rectangle extent did not affect illumination");
                }
            }
            source.target_ = {0, 0, 2.6f};
            LightGizmo back(source);
            scene.Add(back.Emitter());
            if (sample().pixels_[center] > 2) {
                throw std::runtime_error("Area light emitted through its back");
            }
            scene.Remove(*back.Emitter());
        }
    }
    LightSource outside;
    outside.position_ = {30, 50, 1.6f};
    LightGizmo pinned(outside);
    pinned.selected_ = true;
    const auto proxy = pinned.Layout(lens);
    if (!proxy || !proxy->pinned_ || proxy->center_.y < 14 || proxy->center_.x > 306 ||
        !pinned.Hit(lens, {proxy->center_.x, proxy->center_.y}) ||
        pinned.PickGrip(lens, {proxy->center_.x, proxy->center_.y})) {
        throw std::runtime_error("Offscreen light lost its editing proxy");
    }
    pinned.selected_ = false;
    if (pinned.Hit(lens, {proxy->center_.x, proxy->center_.y})) {
        throw std::runtime_error("Offscreen proxy survived deselection");
    }
    for (const auto kind : {XOS::Sr3d::Detail::Lamp::POINT, XOS::Sr3d::Detail::Lamp::SPOT}) {
        XOS::Sr3d::Detail::Lamp lamp;
        lamp.kind_            = kind;
        lamp.elevation_       = 90;
        lamp.reference_       = 1.6f;
        lamp.energy_          = 20;
        const auto atDistance = [&](float distance) {
            lamp.distance_ = distance;
            LightGizmo source(XOS::Sr3d::Detail::LightUnits::Source(lamp));
            scene.Add(source.Emitter());
            const auto result = sample();
            scene.Remove(*source.Emitter());
            return result.pixels_[center];
        };
        if (atDistance(1.6f) <= atDistance(3.2f) + 10) {
            throw std::runtime_error("Orbit radius incorrectly compensated inverse-square falloff");
        }
    }
    const auto ambient = scene.CreateChild<AmbientLight>(Color{.03f, .21f, 1, 1}, 1.f);
    const auto blue    = sample();
    if (blue.pixels_[center + 2] < blue.pixels_[center] + 20) {
        throw std::runtime_error("Ambient tint was lost");
    }
    ambient->intensity_                = 0;
    scene.environment_shadows_enabled_ = false;
    /*
     * Use a split red/blue panorama to make the vertical-axis rotation observable.
     * The thumbnail is independent of the physical lighting under test here.
     */
    std::array<float, 64 * 32 * 3> panorama{};
    for (int pixel = 0; pixel < 64 * 32; ++pixel) {
        panorama[pixel * 3 + (pixel % 64 < 32 ? 0 : 2)] = 1.f;
    }
    scene.environment_ =
        Environment::FromEquirectangular({64, 32}, panorama, Environment::Resolution::COMPACT);
    scene.environment_intensity_ = 1.f;
    scene.environment_rotation_.Set(std::numbers::pi_v<float> * .5f, 0, 0, EulerOrder::ZXY);
    const auto first = sample();
    scene.environment_rotation_.Set(
        std::numbers::pi_v<float> * .5f, 0, std::numbers::pi_v<float>, EulerOrder::ZXY);
    const auto turned = sample();
    if (first.pixels_ == turned.pixels_) {
        throw std::runtime_error("Turning the imported panorama did not change illumination");
    }
    scene.environment_.reset();
    if (sample().pixels_ != dark.pixels_) {
        throw std::runtime_error("Clearing the environment retained stale radiance");
    }
    scene.environment_rotation_.Set(0, 0, 0, EulerOrder::ZXY);
    for (auto preset :
         {LightEnvironment::STUDIO, LightEnvironment::DAWN, LightEnvironment::FOREST}) {
        scene.environment_           = LightingMap(preset);
        scene.environment_intensity_ = 1;
        const auto on                = sample();
        scene.environment_           = scene.environment_->TintedLighting({.05f, .2f, 1.f});
        const auto tinted            = sample();
        if (tinted.pixels_[center] >= on.pixels_[center] ||
            tinted.pixels_[center + 2] != on.pixels_[center + 2]) {
            throw std::runtime_error("IBL tint did not isolate RGB channels");
        }
        scene.environment_intensity_ = 0;
        const auto off               = sample();
        if (on.pixels_[center] < off.pixels_[center] + 10) {
            throw std::runtime_error("IBL intensity missing");
        }
    }
}
}

/** @brief Optionally pin a backend and save images for visual inspection. */
int main(int argc, char** argv) {
    try {
        IsolatedOptions options;
        if (argc > 1) {
            options.backend_ = Parse(argv[1]);
        }
        Isolated renderer(kSize.width_, kSize.height_, options);
        if (argc > 1 && renderer.GetBackend() != options.backend_) {
            throw std::runtime_error("Unexpected backend fallback");
        }
        const char*        folder = argc > 2 ? argv[2] : nullptr;
        PerspectiveCamera  camera;
        OrthographicCamera parallel;
        // Match the UI host's sRGB destination for direct comparisons with source bytes.
        renderer.UseDisplayOutput();
        CheckReference(renderer, camera);
        CheckReference(renderer, parallel);
        renderer.UseAutomaticOutput();
        Exercise(renderer, camera, folder);
        Exercise(renderer, parallel, folder);
        std::cout << "Lights, IBL, overlay and picking passed on backend "
                  << int(renderer.GetBackend()) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

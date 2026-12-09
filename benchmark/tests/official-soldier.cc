/**
 * @file official-soldier.cc
 * @brief Configure the original Soldier model, lights and fixed idle-to-walk transition.
 */

#include "official-soldier.h"

#include "official-frame-sequence.h"
#include "skin-state-fixture.h"
#include "../../components/nerion/animation/mixer.h"
#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/light/hemisphere.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Idle, idle-to-walk blend, established walk and the loop-triggered walk-to-run blend.
 */
constexpr std::array kSoldierCaptureFrames{1u, 44u, 98u, 130u};

/**
 * @brief Convert an authored grayscale sRGB byte to the native linear scene color.
 * @param channel Grayscale channel in [0, 255].
 * @return Opaque linear grayscale color.
 */
Color Gray(std::uint8_t channel) noexcept {
    const auto srgb   = channel / 255.0f;
    const auto linear = srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
    return {linear, linear, linear, 1};
}

/**
 * @brief Resolve a required clip by name and diagnose an incompatible model.
 * @param model Imported Soldier instance.
 * @param name Exported clip name used by the original page.
 * @return Shared clip handle bound to this instance's nodes.
 */
std::shared_ptr<const AnimationClip> RequireClip(const ModelAsset& model, std::string_view name) {
    const auto clip = model.FindAnimation(name);
    if (!clip) {
        throw std::runtime_error("Soldier.glb is missing the animation " + std::string(name));
    }
    return clip;
}

/**
 * @brief Mark every mesh in the imported character as a shadow caster.
 * @param root Imported scene root whose children remain owned during traversal.
 * @return True when the imported character includes at least one skinned caster.
 */
[[nodiscard]] bool EnableCasterMeshes(Object3D& root) {
    std::vector<Object3D*> pending{&root};
    bool                   skinned = false;
    // Visit every descendant, including meshes below the glTF armature root.
    while (!pending.empty()) {
        auto* node = pending.back();
        pending.pop_back();
        if (auto* mesh = dynamic_cast<Mesh*>(node)) {
            mesh->cast_shadow_ = true;
            skinned |= static_cast<bool>(mesh->skin_);
        }
        for (const auto& child : node->Children()) {
            pending.push_back(child.get());
        }
    }
    return skinned;
}

/**
 * @brief Own the native scene and replay the original page's Idle to Walk control at known ticks.
 */
class SoldierScene final {
public:

    /**
     * @brief Configure the authored camera, ground, lighting and animated meshes.
     * @param asset Original glTF binary model selected by the acceptance harness.
     */
    explicit SoldierScene(const std::filesystem::path& asset)
        : model_(ModelLoader{}.Load(asset)),
          walk_clip_(RequireClip(model_, "Walk")),
          idle_(mixer_.ClipAction(RequireClip(model_, "Idle"))),
          walk_(mixer_.ClipAction(walk_clip_)),
          run_(mixer_.ClipAction(RequireClip(model_, "Run"))) {
        scene_.background_ = Gray(0xa0);
        scene_.fog_        = Fog{*scene_.background_, 10, 50};
        scene_.SetMsaaSamples(4);
        scene_.shadows_enabled_ = true;
        scene_.shadow_map_size_ = 512;

        camera_.position_.Set(1, 2, -3);
        camera_.LookAt(0, 1, 0);

        const auto sky = std::make_shared<HemisphereLight>(Gray(0xff), Gray(0x8d), 3);
        sky->position_.Set(0, 20, 0);
        scene_.Add(sky);
        const auto light = std::make_shared<DirectionalLight>(Gray(0xff), 3);
        light->position_.Set(-3, 10, -10);
        light->cast_shadow_        = true;
        light->shadow_extent_      = 2;
        light->shadow_.near_plane_ = 0.1f;
        light->shadow_.far_plane_  = 40;
        scene_.Add(light);

        // Match the ground's depth policy so it only receives the character's shadow.
        MeshPhongMaterial floor;
        floor.color_                = Gray(0xcb);
        floor.depth_write_override_ = false;
        const auto ground           = std::make_shared<Mesh>(Geometry::Plane(100, 100), floor);
        ground->rotation_.x_        = -std::numbers::pi_v<float> / 2;
        ground->receive_shadow_     = true;
        scene_.Add(ground);

        // A mesh import without skin bindings cannot serve as an animation performance sample.
        if (!model_.scene_ || !EnableCasterMeshes(*model_.scene_)) {
            throw std::runtime_error("Soldier.glb did not produce a skinned shadow caster");
        }
        scene_.Add(model_.scene_);
    }

    /**
     * @brief Borrow the view used by both capture and benchmark helpers.
     * @return Scene and camera view valid for this fixture's lifetime.
     */
    [[nodiscard]] SceneView View() const {
        return SceneView{scene_, camera_};
    }

    /**
     * @brief Step at 60 Hz, fading to walk on frame 30 and to run after the next walk loop.
     * @param frame One-based destination tick, restarting when the sequence loops.
     */
    void AdvanceTo(unsigned frame) {
        // A benchmark starts its timed sequence at frame 1 again after warmup.
        if (frame_ == 0 || frame <= frame_) {
            mixer_.SetEventCallback({});
            idle_.Play();
            frame_       = 0;
            run_started_ = false;
        }
        // Captures request sparse ticks. Evaluate intervening poses without allocating render work.
        while (frame_ < frame) {
            if (++frame_ == 30) {
                idle_.CrossFadeTo(walk_, 0.5, true);
            }
            // The stock UI requests walk-to-run only once the initial fade has settled.
            if (frame_ == 65) {
                mixer_.SetEventCallback([this](const AnimationEvent& event) {
                    if (event.type_ == AnimationEventType::LOOP && event.clip_ == walk_clip_) {
                        walk_.CrossFadeTo(run_, 2.5, true);
                        run_started_ = true;
                        mixer_.SetEventCallback({});
                    }
                });
            }
            mixer_.Update(1.0 / 60);
        }
        if (frame >= kSoldierCaptureFrames.back() && !run_started_) {
            throw std::runtime_error("Soldier walk did not reach the loop to start running");
        }
    }

private:

    /**
     * @brief Shared scene and camera for native animation capture and measurement.
     */
    Scene             scene_;
    PerspectiveCamera camera_{45, 1, 100};

    /**
     * @brief Imported instance and the mixer driving its authored clip bindings.
     */
    ModelAsset     model_;
    AnimationMixer mixer_;

    /**
     * @brief Identity of the walk action used to recognize its next loop event.
     */
    std::shared_ptr<const AnimationClip> walk_clip_;

    /**
     * @brief Idle, walk and run controls and the last evaluated one-based tick.
     */
    AnimationAction idle_;
    AnimationAction walk_;
    AnimationAction run_;
    unsigned        frame_{};

    /**
     * @brief Whether the requested walk-to-run transition has started in this replay.
     */
    bool run_started_{};
};

}  // namespace

/**
 * @brief Capture the deterministic frames of the Soldier stock scene port.
 * @param renderer Hardware device selected by the caller.
 * @param asset Path to the pinned GLB.
 * @return Comparison sheet of idle, walk and both transition samples.
 */
Image CaptureOfficialSoldier(Isolated& renderer, const std::filesystem::path& asset) {
    SoldierScene soldier{asset};
    return CaptureOfficialFrames(
        renderer,
        soldier.View(),
        [&](unsigned frame) { soldier.AdvanceTo(frame); },
        kSoldierCaptureFrames);
}

/**
 * @brief Execute the same scripted transition without downloading output pixels.
 * @param options Backend and native driver settings.
 * @param asset Path to the pinned GLB.
 */
void BenchmarkOfficialSoldier(const IsolatedOptions& options, const std::filesystem::path& asset) {
    SoldierScene soldier{asset};
    BenchmarkOfficialFrames(
        options, soldier.View(), [&](unsigned frame) { soldier.AdvanceTo(frame); });
}

/**
 * @brief Record the effective draw palettes and skinned vertices without opening a GPU device.
 * @param asset Path to the original Soldier GLB.
 * @param directory Existing output directory for all four snapshots.
 */
void WriteOfficialSoldierSkinStates(
    const std::filesystem::path& asset,
    const std::filesystem::path& directory) {
    SoldierScene soldier{asset};
    const auto   view = soldier.View();
    // Use the image sequence's own camera and update routine so both checks sample the same pose.
    for (const auto frame : kSoldierCaptureFrames) {
        soldier.AdvanceTo(frame);
        WriteSkinState(
            view.GetScene(),
            view.Camera(),
            kOfficialCaptureSize,
            directory / (std::to_string(frame) + ".skin"));
    }
}

}  // namespace XOS::Nerion::test

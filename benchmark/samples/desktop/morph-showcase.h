/**
 * @file morph-showcase.h
 * @brief Face close-up with interruptible glTF morph weight transitions.
 */

#ifndef NXR_SAMPLES_DESKTOP_MORPH_SHOWCASE_H
#define NXR_SAMPLES_DESKTOP_MORPH_SHOWCASE_H

#include "nerion/animation/mixer.h"
#include "nerion/asset/model/loader.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/light/ambient.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene-bounds.h"
#include "nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace XOS::Nerion::sample {

/**
 * @brief Demonstrates simultaneous glTF face controls and recorded morph playback.
 */
class MorphShowcase final {
public:

    /**
     * @brief Keys 1 through 4 select these expressions. Face Cap also supports Recorded on key 5.
     */
    static constexpr std::array<std::string_view, 4> expressions_{
        "Neutral",
        "Angry",
        "Surprised",
        "Sad"};

    /**
     * @brief Expression index for the asset's recorded facial motion.
     */
    static constexpr std::size_t recorded_ = expressions_.size();

    /**
     * @brief Find the locally prepared Face Cap GLB relative to the sample asset directory.
     */
    [[nodiscard]] static std::filesystem::path FaceCapPath(const std::filesystem::path& assets) {
        return assets.parent_path().parent_path().parent_path() /
               "build/model-reference/FaceCap-r187.glb";
    }

    /**
     * @brief Bind the face controls once and set up a close-up in the caller's scene.
     * @param scene Scene that will own the model and lights.
     * @param path The Face Cap or RobotExpressive GLB.
     */
    MorphShowcase(Scene& scene, const std::filesystem::path& path) {
        const auto asset   = ModelLoader{}.Load(path);
        const auto meshes  = asset.MorphMeshes();
        const bool faceCap = std::ranges::any_of(meshes, [](const auto& mesh) {
            return mesh->GetMorphTargetIndex("jawOpen").has_value() &&
                   mesh->GetMorphTargetIndex("eyeBlink_L").has_value();
        });
        Bind(meshes, faceCap);
        if (faceCap) {
            BindRecording(asset);
        }

        camera_ = FaceCamera(meshes, faceCap);
        scene.Add(asset.scene_);
        scene.background_            = Color{0.038f, 0.055f, 0.080f, 1};
        scene.environment_           = Environment::Studio();
        scene.environment_intensity_ = 0.48f;
        scene.Add(std::make_shared<AmbientLight>(Color{0.82f, 0.9f, 1, 1}, 0.35f));
        const auto key = std::make_shared<DirectionalLight>(Color{1, 0.88f, 0.76f, 1}, 2.2f);
        key->position_.Set(-3, 4, 6);
        scene.Add(key);
        const auto fill = std::make_shared<DirectionalLight>(Color{0.48f, 0.68f, 1, 1}, 1.35f);
        fill->position_.Set(3, 2, -4);
        scene.Add(fill);
    }

    /**
     * @brief Borrow the close-up camera. The sample keeps bones in the bind pose.
     */
    [[nodiscard]] const PerspectiveCamera& Camera() const noexcept {
        return camera_;
    }

    /**
     * @brief Return the selected expression index in expressions_.
     */
    [[nodiscard]] std::size_t Expression() const noexcept {
        return expression_;
    }

    /**
     * @brief Reports whether the sample found an authored facial weight clip.
     */
    [[nodiscard]] bool HasRecording() const noexcept {
        return recorded_weights_ != nullptr;
    }

    /**
     * @brief Return the label for the selected manual expression or recorded animation.
     */
    [[nodiscard]] std::string_view Label() const noexcept {
        return expression_ == recorded_ ? "Recorded" : expressions_[expression_];
    }

    /**
     * @brief Ease toward another expression, starting from the current blended weights.
     * @param expression Index in expressions_, or recorded_ when HasRecording() returns true.
     * @param seconds Time on the same clock supplied to Update().
     */
    void Select(std::size_t expression, double seconds) {
        if (expression > recorded_ || (expression == recorded_ && !HasRecording())) {
            throw std::out_of_range("Face expression index out of range");
        }
        if (expression != expression_) {
            source_     = displayed_;
            expression_ = expression;
            started_    = seconds;
            last_ease_  = -1.0f;
        }
    }

    /**
     * @brief Resolve a CLI expression name. A missing name selects the base face.
     */
    [[nodiscard]] static std::size_t IndexOf(std::string_view name) {
        if (name == "Recorded") {
            return recorded_;
        }
        const auto found = std::ranges::find(expressions_, name.empty() ? expressions_[0] : name);
        if (found == expressions_.end()) {
            throw std::invalid_argument("Unknown expression " + std::string{name});
        }
        return static_cast<std::size_t>(found - expressions_.begin());
    }

    /**
     * @brief Write changed weights. Returns true when the View needs to redraw.
     */
    bool Update(double seconds) {
        const double elapsed   = std::max(0.0, seconds - started_);
        const float  fraction  = static_cast<float>(std::min(elapsed / 0.45, 1.0));
        const float  ease      = fraction * fraction * (3.0f - 2.0f * fraction);
        const bool   recording = expression_ == recorded_;
        if (!recording && ease == last_ease_) {
            return false;
        }
        last_ease_ = ease;
        if (recording) {
            recording_.SetTime(elapsed);
        }
        bool changed = false;
        for (std::size_t i = 0; i < bindings_.size(); ++i) {
            const auto& [weights, channel, presets] = bindings_[i];
            float target                            = 0;
            if (recording) {
                if (weights == recorded_target_) {
                    target = recorded_weights_->Values()[channel];
                }
            } else if (expression_ > 0) {
                target = presets[expression_ - 1];
            }
            const float current = std::lerp(source_[i], target, ease);
            if (current != displayed_[i]) {
                weights->Set(channel, current);
                displayed_[i] = current;
                changed       = true;
            }
        }
        return changed;
    }

private:

    /**
     * @brief Cached instance state, authored channel index and its three manual expression peaks.
     */
    using Binding = std::tuple<std::shared_ptr<MorphWeights>, std::size_t, std::array<float, 3>>;

    /**
     * @brief Combine brows, eyelids, cheeks, nose, lips and jaw with independent L/R influences.
     */
    [[nodiscard]] static std::array<float, 3> FaceCapPresets(std::string_view channel) noexcept {
        // The three columns correspond to Angry, Surprised and Sad.
        using Row = std::pair<std::string_view, std::array<float, 3>>;
        constexpr std::array controls{
            Row{     "browInnerUp", {0.00f, 0.98f, 0.80f}},
            Row{      "browDown_L", {0.97f, 0.00f, 0.17f}},
            Row{      "browDown_R", {0.80f, 0.00f, 0.13f}},
            Row{   "browOuterUp_L", {0.00f, 0.88f, 0.18f}},
            Row{   "browOuterUp_R", {0.00f, 0.96f, 0.11f}},
            Row{       "eyeWide_L", {0.00f, 0.78f, 0.00f}},
            Row{       "eyeWide_R", {0.08f, 0.87f, 0.00f}},
            Row{     "eyeSquint_L", {0.84f, 0.00f, 0.26f}},
            Row{     "eyeSquint_R", {0.74f, 0.00f, 0.32f}},
            Row{      "eyeBlink_L", {0.12f, 0.00f, 0.22f}},
            Row{      "eyeBlink_R", {0.00f, 0.00f, 0.32f}},
            Row{   "cheekSquint_L", {0.53f, 0.00f, 0.00f}},
            Row{   "cheekSquint_R", {0.50f, 0.00f, 0.00f}},
            Row{     "noseSneer_L", {0.66f, 0.00f, 0.00f}},
            Row{     "noseSneer_R", {0.48f, 0.00f, 0.00f}},
            Row{         "jawOpen", {0.19f, 0.88f, 0.04f}},
            Row{         "jawLeft", {0.12f, 0.00f, 0.00f}},
            Row{     "mouthFunnel", {0.00f, 0.50f, 0.00f}},
            Row{     "mouthPucker", {0.00f, 0.19f, 0.00f}},
            Row{    "mouthFrown_L", {0.27f, 0.00f, 0.83f}},
            Row{    "mouthFrown_R", {0.16f, 0.00f, 0.92f}},
            Row{ "mouthShrugLower", {0.00f, 0.00f, 0.48f}},
            Row{  "mouthUpperUp_L", {0.42f, 0.00f, 0.00f}},
            Row{  "mouthUpperUp_R", {0.33f, 0.00f, 0.00f}},
            Row{"mouthLowerDown_L", {0.00f, 0.32f, 0.00f}},
            Row{"mouthLowerDown_R", {0.00f, 0.32f, 0.00f}},
            Row{    "mouthPress_L", {0.25f, 0.00f, 0.15f}},
            Row{    "mouthPress_R", {0.30f, 0.00f, 0.21f}}
        };
        const auto found = std::ranges::find(controls, channel, &Row::first);
        return found == controls.end() ? std::array<float, 3>{} : found->second;
    }

    /**
     * @brief Build one binding per channel of each independent glTF weight instance.
     */
    void Bind(const std::vector<std::shared_ptr<Mesh>>& meshes, bool faceCap) {
        std::array<bool, 3> hasExpression{};
        for (const auto& mesh : meshes) {
            const auto& weights   = mesh->GetMorphWeights();
            const bool  duplicate = std::ranges::any_of(
                bindings_, [&](const Binding& binding) { return std::get<0>(binding) == weights; });
            if (duplicate) {
                continue;
            }
            const auto targets = mesh->GetGeometry()->MorphTargets();
            for (std::size_t channel = 0; channel < targets.size(); ++channel) {
                const auto& name    = targets[channel].name_;
                auto        presets = faceCap ? FaceCapPresets(name) : std::array<float, 3>{};
                for (std::size_t i = 0; i < presets.size(); ++i) {
                    if (!faceCap && name == expressions_[i + 1]) {
                        presets[i] = 1.0f;
                    }
                    hasExpression[i] |= presets[i] != 0.0f;
                }
                // Keep all Face Cap channels so an animated pose can ease back to a static pose.
                if (faceCap || std::ranges::any_of(presets, [](float peak) { return peak != 0; })) {
                    weights->Set(channel, 0.0f);
                    bindings_.emplace_back(weights, channel, presets);
                }
            }
        }
        if (!std::ranges::all_of(hasExpression, [](bool found) { return found; })) {
            throw std::logic_error("The model is missing required face controls");
        }
        source_.resize(bindings_.size());
        displayed_.resize(bindings_.size());
    }

    /**
     * @brief Link the recorded face track to scratch weights so transitions remain interruptible.
     */
    void BindRecording(const ModelAsset& asset) {
        for (const auto& clip : asset.animations_) {
            for (const auto& track : clip->tracks_) {
                const auto weights = track.morph_.lock();
                if (track.property_ != AnimationTrack::Property::MORPH_WEIGHTS || !weights) {
                    continue;
                }
                // Sample the authored weights while holding head and eye transforms fixed.
                auto recording       = std::make_shared<AnimationClip>();
                recording->name_     = clip->name_;
                recording->duration_ = clip->duration_;
                recording->tracks_.push_back(track);
                recorded_target_  = weights;
                recorded_weights_ = std::make_shared<MorphWeights>(weights->Values().size());
                recording->tracks_.front().morph_ = recorded_weights_;
                recording_.ClipAction(std::move(recording)).Play();
                return;
            }
        }
    }

    /**
     * @brief Fit the face's base geometry so the camera works across GLB unit scales.
     */
    [[nodiscard]] static PerspectiveCamera FaceCamera(
        const std::vector<std::shared_ptr<Mesh>>& meshes,
        bool                                      faceCap) {
        constexpr float infinity = std::numeric_limits<float>::infinity();
        Vec3            minimum{infinity, infinity, infinity};
        Vec3            maximum{-infinity, -infinity, -infinity};
        for (const auto& mesh : meshes) {
            if (const auto bounds = SceneBounds::From(*mesh)) {
                minimum.Set(
                    std::min(minimum.x_, bounds->minimum_.x_),
                    std::min(minimum.y_, bounds->minimum_.y_),
                    std::min(minimum.z_, bounds->minimum_.z_));
                maximum.Set(
                    std::max(maximum.x_, bounds->maximum_.x_),
                    std::max(maximum.y_, bounds->maximum_.y_),
                    std::max(maximum.z_, bounds->maximum_.z_));
            }
        }
        if (!std::isfinite(minimum.x_)) {
            throw std::logic_error("Face morph meshes contain no visible geometry");
        }
        const float span = std::max({maximum.x_ - minimum.x_, maximum.y_ - minimum.y_, 1e-4f});
        const Vec3  center{
            (minimum.x_ + maximum.x_) * 0.5f,
            (minimum.y_ + maximum.y_) * 0.5f - (faceCap ? 0.0f : 0.1f) * span,
            (minimum.z_ + maximum.z_) * 0.5f};
        PerspectiveCamera camera{28, span * 0.02f, span * 16};
        camera.position_.Set(
            center.x_ - 0.22f * span, center.y_ + 0.08f * span, center.z_ + 3.5f * span);
        camera.LookAt(center.x_, center.y_, center.z_);
        return camera;
    }

    /**
     * @brief Per-expression influence bindings, cached across display frames.
     */
    std::vector<Binding> bindings_;

    /**
     * @brief Initial and last submitted influences in binding order.
     */
    std::vector<float> source_;
    std::vector<float> displayed_;

    /**
     * @brief Authored clip sampler and the separate destinations for sampled and displayed values.
     */
    AnimationMixer                recording_;
    std::shared_ptr<MorphWeights> recorded_weights_;
    std::shared_ptr<MorphWeights> recorded_target_;

    /**
     * @brief Start time and last smoothstep value, used to skip stable manual poses.
     */
    double started_{};
    float  last_ease_{-1.0f};

    /**
     * @brief Current preset or recorded mode.
     */
    std::size_t expression_{};

    /**
     * @brief Camera used by the window and deterministic capture tools.
     */
    PerspectiveCamera camera_;
};

}  // namespace XOS::Nerion::sample

#endif

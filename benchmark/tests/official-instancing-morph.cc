/**
 * @file official-instancing-morph.cc
 * @brief Import and animate the stock r187 Horse instancing workload at fixed ticks.
 */

#include "official-instancing-morph.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/animation/mixer.h"
#include "../../components/nerion/animation/sampling.h"
#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/hemisphere.h"
#include "../../components/nerion/scene/light/sun.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Reproduce the seeded sequence inserted before the page's original random calls.
 * @param state Updated 32-bit generator state.
 * @return Uniform fraction from zero through one exclusive.
 */
[[nodiscard]] double SampleRandom(std::uint32_t& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return static_cast<double>(state) / 4294967296.0;
}

/**
 * @brief Decode a channel from the page's CSS sRGB color space to linear light.
 * @param channel Normalized sRGB component.
 * @return Component for a Nerion material or instance tint.
 */
[[nodiscard]] float DecodeSrgb(double channel) {
    return static_cast<float>(
        channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4));
}

/**
 * @brief Decode the stock sky and grass hexadecimal colors.
 * @param hex Packed sRGB bytes in RGB order.
 * @return Opaque linear color.
 */
[[nodiscard]] Color DecodeColor(unsigned hex) {
    return {
        DecodeSrgb((hex >> 16) / 255.0),
        DecodeSrgb(((hex >> 8) & 255) / 255.0),
        DecodeSrgb((hex & 255) / 255.0),
        1};
}

/**
 * @brief Match the page's CSS tint with 50 percent saturation and 66 percent lightness.
 * @param hue Hue in turns.
 * @return Linear RGB multiplier for one horse.
 */
[[nodiscard]] Vec3 HorseColor(double hue) {
    constexpr double kLightness  = 0.66;
    constexpr double kSaturation = 0.5;
    constexpr double kHigh       = kLightness + kSaturation - kLightness * kSaturation;
    constexpr double kLow        = 2 * kLightness - kHigh;
    // Evaluate the RGB phases independently on the wrapped CSS hue ramp.
    const auto channel = [](double t) {
        t -= std::floor(t);
        const double level = std::clamp(std::min(t * 6, (2.0 / 3.0 - t) * 6), 0.0, 1.0);
        return DecodeSrgb(kLow + (kHigh - kLow) * level);
    };
    return {channel(hue + 1.0 / 3.0), channel(hue), channel(hue - 1.0 / 3.0)};
}

/**
 * @brief Own the stock Horse mesh, camera and independent animation phases.
 */
class MorphHorses final {
public:

    /**
     * @brief Configure the authored scene and validate its direct sampling assumptions.
     * @param asset Original glTF binary with the Horse animation.
     * @param shadows Enables the stock page's two camera-fitted cascades.
     * @param cullCasters Whether the horse instances can be culled from the camera pass.
     */
    explicit MorphHorses(const std::filesystem::path& asset, bool shadows, bool cullCasters)
        : model_(ModelLoader{}.Load(asset)) {
        // The source animates a single unskinned primitive with one fully keyed weight track.
        const auto meshes = model_.MorphMeshes();
        if (meshes.size() != 1 || model_.animations_.size() != 1) {
            throw std::runtime_error("Expected the original Horse.glb mesh and clip");
        }
        source_           = meshes.front();
        const auto& clip  = model_.animations_.front();
        const auto  count = source_->GetGeometry()->MorphTargets().size();
        if (count != target_count_ || clip->tracks_.size() != 1 || !(clip->duration_ > 0) ||
            clip->tracks_.front().property_ != AnimationTrack::Property::MORPH_WEIGHTS ||
            !clip->tracks_.front().morph_indices_.empty() ||
            clip->tracks_.front().interpolation_ != AnimationTrack::Interpolation::LINEAR ||
            clip->tracks_.front().times_.empty() ||
            clip->tracks_.front().weight_keys_.size() !=
                target_count_ * clip->tracks_.front().times_.size()) {
            throw std::runtime_error("Expected the original Horse.glb weight curve");
        }
        mixer_.ClipAction(clip).Play();

        const auto sky     = DecodeColor(0x99ddff);
        const auto grass   = DecodeColor(0x669933);
        scene_.background_ = sky;
        scene_.fog_        = Fog{sky, 5000, 10000};
        scene_.SetMsaaSamples(4);
        scene_.shadows_enabled_ = shadows;
        scene_.shadow_map_size_ = 2048;

        const auto sun = scene_.CreateChild<SunLight>(Color{1, 1, 1, 1}, 2);
        sun->position_.Set(200, 1000, 50);
        sun->cast_shadow_       = true;
        sun->shadow_.far_plane_ = 10000;
        scene_.CreateChild<HemisphereLight>(sky, grass, 0.5f);

        MeshStandardMaterial floor;
        floor.color_         = grass;
        const auto ground    = scene_.CreateChild<Mesh>(Geometry::Plane(1000000, 1000000), floor);
        ground->rotation_.x_ = -std::numbers::pi_v<float> / 2;
        ground->receive_shadow_ = true;

        // The page fills its Float32Array before using the same random stream for positions/tints.
        std::uint32_t state = 0x4e585231u;
        for (auto& offset : offsets_) {
            offset = static_cast<float>(SampleRandom(state) * 3);
        }
        std::vector<MeshInstance> placements(instance_count_);
        for (std::size_t index = 0; index < placements.size(); ++index) {
            auto& placement = placements[index];
            placement.matrix_[12] =
                static_cast<float>(5000.0 - 300.0 * (index / 32) + 200.0 * SampleRandom(state));
            placement.matrix_[14] = 5000.0f - 300.0f * static_cast<float>(index % 32);
            placement.color_      = HorseColor(SampleRandom(state));
        }
        mesh_ = scene_.CreateChild<InstancedMesh>(
            source_->GetGeometry(),
            source_->material_,
            std::make_shared<InstanceData>(std::move(placements)));
        mesh_->cast_shadow_    = true;
        mesh_->frustum_culled_ = cullCasters;
    }

    /**
     * @brief Borrow the fixture's scene and camera for capture or measurement.
     * @return View valid until the fixture is destroyed.
     */
    [[nodiscard]] SceneView View() const {
        return SceneView{scene_, camera_};
    }

    /**
     * @brief Evaluate all independent Morph weights and move the camera along the original orbit.
     * @param frame One-based animation tick at 60 Hz.
     * @param mixer Use the ordinary mixer and source mesh to supply the control pose.
     */
    void SetPose(unsigned frame, bool mixer) {
        const double time = frame / 60.0;
        camera_.position_.Set(
            static_cast<float>(std::sin(time / 10) * 3000),
            static_cast<float>(1500 + 1000 * std::cos(time / 5)),
            static_cast<float>(std::cos(time / 10) * 3000));
        camera_.LookAt(0, 0, 0);

        const auto& clip  = *model_.animations_.front();
        const auto& track = clip.tracks_.front();
        // A full-weight single track needs no property blending. Reuse one temporary pose.
        std::array<float, target_count_> sample;
        for (std::size_t index = 0; index < offsets_.size(); ++index) {
            const double seconds = time + offsets_[index];
            if (mixer) {
                mixer_.SetTime(seconds);
                mesh_->SetMorphAt(index, *source_);
            } else {
                Detail::SampleMorph(
                    track, static_cast<float>(std::fmod(seconds, clip.duration_)), sample);
                mesh_->SetMorphAt(index, sample);
            }
        }
    }

private:

    /**
     * @brief Number of original slots in the 32 by 32 grid.
     */
    static constexpr std::size_t instance_count_ = 1024;

    /**
     * @brief Number of relative targets in the pinned Horse primitive.
     */
    static constexpr std::size_t target_count_ = 15;

    /**
     * @brief Imported clip and source nodes retained for the control sampler.
     */
    ModelAsset model_;

    /**
     * @brief Authored mesh whose live coefficients are read after each control sample.
     */
    std::shared_ptr<Mesh> source_;

    /**
     * @brief Control sampler using regular scene animation bindings.
     */
    AnimationMixer mixer_;

    /**
     * @brief Rendered lighting, ground and horse instancer.
     */
    Scene scene_;

    /**
     * @brief Stock perspective camera with large world-space clipping distances.
     */
    PerspectiveCamera camera_{60, 100, 10000};

    /**
     * @brief Draw node retaining one staged pose per horse.
     */
    std::shared_ptr<InstancedMesh> mesh_;

    /**
     * @brief Full seeded animation phases in the same Float32 order as the reference.
     */
    std::array<float, instance_count_> offsets_{};
};

}  // namespace

/**
 * @brief Capture the deterministic native pose sequence using the original Horse asset.
 * @param renderer Native graphics device.
 * @param asset Original Horse.glb.
 * @param shadows Enables the stock camera-fitted shadow cascades.
 * @param mixer Selects the ordinary animation mixer as a native control.
 * @param standalone Uses the public single-scene path, kept in sync with measurement.
 * @param cullCasters Whether the horse instances can be culled from the camera pass.
 * @return Vertically stacked frame captures.
 */
Image CaptureOfficialInstancingMorph(
    Isolated&                    renderer,
    const std::filesystem::path& asset,
    bool                         shadows,
    bool                         mixer,
    bool                         standalone,
    bool                         cullCasters) {
    MorphHorses fixture(asset, shadows, cullCasters);
    return CaptureOfficialFrames(
        renderer,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame, mixer); },
        kOfficialCaptureFrames,
        {.srgb_ = true, .srgb_before_resolve_ = true},
        standalone);
}

/**
 * @brief Measure the complete native animation and scene render through GPU completion.
 * @param options Device selection and profiling options.
 * @param asset Original Horse.glb.
 * @param shadows Enables the stock camera-fitted shadow cascades.
 * @param mixer Selects the ordinary animation mixer as a native control.
 * @param standalone Uses the public single-scene path, kept in sync with capture.
 * @param cullCasters Whether the horse instances can be culled from the camera pass.
 */
void BenchmarkOfficialInstancingMorph(
    const IsolatedOptions&       options,
    const std::filesystem::path& asset,
    bool                         shadows,
    bool                         mixer,
    bool                         standalone,
    bool                         cullCasters) {
    MorphHorses fixture(asset, shadows, cullCasters);
    BenchmarkOfficialFrames(
        options,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame, mixer); },
        {.srgb_ = true, .srgb_before_resolve_ = true},
        {},
        standalone);
}

}  // namespace XOS::Nerion::test

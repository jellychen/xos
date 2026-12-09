/**
 * @file official-instancing-dynamic.cc
 * @brief Match the animated columns, camera and authored room lighting of the r187 example.
 */

#include "official-instancing-dynamic.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/scene/camera/cube.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/cube-render-target.h"
#include "../../components/nerion/scene/light/point.h"
#include "../../components/nerion/scene/scene.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief One device-independent instance grid and its per-column phase offsets.
 */
struct DynamicGrid {
    /**
     * @brief Shared geometry and active instance slots owned by the fixture scene.
     */
    std::shared_ptr<InstancedMesh> mesh_;

    /**
     * @brief Local matrices for the full-transform control.
     */
    std::vector<std::array<float, 16>> matrices_;

    /**
     * @brief Reusable local origins. The official animation changes only the Y coordinate.
     */
    std::vector<Vec3> translations_;

    /**
     * @brief Deterministic phase offsets in the original instance order.
     */
    std::vector<double> seeds_;
};

/**
 * @brief Advance the same seeded random input used by the original-page capture hook.
 * @param state Previous 32-bit state, updated in place.
 * @return Uniform variate in [0, 1) with one sample per authored random call.
 */
[[nodiscard]] double SampleRandom(std::uint32_t& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return static_cast<double>(state) / 4294967296.0;
}

/**
 * @brief Decode a color channel authored as an sRGB byte.
 * @param byte Display code from zero to 255.
 * @return Equivalent linear channel in the renderer's working color space.
 */
[[nodiscard]] float LinearChannel(unsigned byte) {
    const auto srgb = static_cast<double>(byte) / 255.0;
    return static_cast<float>(srgb <= 0.04045 ? srgb / 12.92
                                             : std::pow((srgb + 0.055) / 1.055, 2.4));
}

/**
 * @brief Recreate the room geometry, emitters and punctual light before environment capture.
 * @param room Scene sampled from the original probe origin.
 */
void ConfigureRoom(Scene& room) {
    room.position_.y_ = -3.5f;
    const auto geometry = Geometry::Box();
    const auto light = room.CreateChild<PointLight>(Color{1, 1, 1, 1}, 900, 28, 2);
    light->position_.Set(0.418f, 16.199f, 0.300f);
    MeshStandardMaterial interior;
    interior.side_ = MaterialSide::BACK;
    const auto shell = room.CreateChild<Mesh>(geometry, interior);
    shell->position_.Set(-0.757f, 13.219f, 0.717f);
    shell->scale_.Set(31.713f, 28.305f, 28.591f);

    // Each row gives the position, Y rotation and dimensions of an opaque room object.
    constexpr std::array<std::array<float, 7>, 6> kBoxes{{
        {-10.906f, 2.009f, 1.846f, -0.195f, 2.328f, 7.905f, 4.651f},
        {-5.607f, -0.754f, -0.758f, 0.994f, 1.970f, 1.534f, 3.955f},
        {6.167f, 0.857f, 7.803f, 0.561f, 3.927f, 6.285f, 3.687f},
        {-2.017f, 0.018f, 6.124f, 0.333f, 2.002f, 4.566f, 2.064f},
        {2.291f, -0.756f, -2.621f, -0.286f, 1.546f, 1.552f, 1.496f},
        {-2.193f, -0.369f, -5.547f, 0.516f, 3.875f, 3.487f, 2.986f},
    }};
    for (const auto& [x, y, z, angle, width, height, depth] : kBoxes) {
        auto box = room.CreateChild<Mesh>(geometry, MeshStandardMaterial{});
        box->position_.Set(x, y, z);
        box->rotation_.y_ = angle;
        box->scale_.Set(width, height, depth);
    }

    // The panels emit these linear radiance values without reflecting the punctual light.
    constexpr std::array<std::array<float, 7>, 6> kPanels{{
        {-16.116f, 14.37f, 8.208f, 0.1f, 2.428f, 2.739f, 50},
        {-16.109f, 18.021f, -8.207f, 0.1f, 2.425f, 2.751f, 50},
        {14.904f, 12.198f, -1.832f, 0.15f, 4.265f, 6.331f, 17},
        {-0.462f, 8.89f, 14.520f, 4.38f, 5.441f, 0.088f, 43},
        {3.235f, 11.486f, -12.541f, 2.5f, 2.0f, 0.1f, 20},
        {0, 20, 0, 1, 0.1f, 1, 100},
    }};
    for (const auto& [x, y, z, width, height, depth, radiance] : kPanels) {
        auto panel =
            room.CreateChild<Mesh>(geometry, MeshBasicMaterial{{radiance, radiance, radiance, 1}});
        panel->position_.Set(x, y, z);
        panel->scale_.Set(width, height, depth);
    }
}

/**
 * @brief Build the 100×100 column grid using the stock random input order.
 * @param scene Main view's scene with a separately prepared room environment.
 * @param texture File supplying the columns' sRGB color texture.
 * @return Shared mesh and reusable local matrices in the exact submitted slot order.
 */
[[nodiscard]] DynamicGrid ConfigureGrid(Scene& scene, const std::filesystem::path& texture) {
    constexpr std::size_t kSide = 100;
    constexpr std::size_t kCount = kSide * kSide;
    constexpr float kCenter = static_cast<float>(kSide - 1) * 0.5f;
    scene.background_ = Color{LinearChannel(0xad), LinearChannel(0xd8), LinearChannel(0xe6), 1};
    scene.SetMsaaSamples(4);
    MeshStandardMaterial material;
    material.map_ = Texture::Load(
        texture, TextureColorSpace::SRGB, {.mipmap_ = TextureSampling::Mipmap::LINEAR});

    std::vector<MeshInstance> instances(kCount);
    DynamicGrid grid;
    grid.matrices_.resize(kCount);
    grid.translations_.resize(kCount);
    grid.seeds_.resize(kCount);
    std::uint32_t state = 0x4e585231u;
    for (std::size_t index = 0; index < kCount; ++index) {
        // The author's hue is red. The initial cyan multiplier leaves equal G and B.
        const auto saturation = 0.5 + 0.5 * SampleRandom(state);
        const auto lightness = 0.5 + 0.5 * SampleRandom(state);
        const auto maximum = lightness + saturation - lightness * saturation;
        const auto channel = static_cast<float>(2.0 * lightness - maximum);
        auto& instance = instances[index];
        instance.matrix_[5] = 2;
        instance.matrix_[12] = kCenter - static_cast<float>(index / kSide);
        instance.matrix_[14] = kCenter - static_cast<float>(index % kSide);
        instance.color_ = {0, channel, channel};
        grid.matrices_[index]     = instance.matrix_;
        grid.translations_[index] = {instance.matrix_[12], 0, instance.matrix_[14]};
        grid.seeds_[index]        = SampleRandom(state);
    }
    auto data = std::make_shared<InstanceData>(std::move(instances));
    grid.mesh_ = scene.CreateChild<InstancedMesh>(Geometry::Box(), material, data);
    return grid;
}

/**
 * @brief Evaluate the original height function using the same arithmetic in either mode.
 * @param grid Instance order and deterministic phase offsets.
 * @param frame One-based tick in the deterministic pre-transition interval.
 * @param write Receives the slot and its next local Y position.
 */
void VisitColumnHeights(const DynamicGrid& grid, unsigned frame, const auto& write) {
    const auto time = frame / 60.0;
    for (std::size_t index = 0; index < grid.seeds_.size(); ++index) {
        const auto phase = grid.seeds_[index];
        write(index, static_cast<float>(std::abs(std::sin(2 * (time + phase) + phase))));
    }
}

/**
 * @brief Update the stock camera trajectory and publish all animated column heights.
 * @param grid Instance slots and reusable transform array.
 * @param camera View camera updated at the same tick.
 * @param frame One-based tick in the deterministic pre-transition interval.
 * @param fullMatrices Use full affine writes for the same animation.
 */
void SetDynamicPose(
    DynamicGrid& grid, PerspectiveCamera& camera, unsigned frame, bool fullMatrices) {
    const auto time = frame / 60.0;
    const auto sweep = std::sin(time / 4.0);
    const auto height = std::cos(time / 2.0);
    camera.position_.Set(static_cast<float>(10 * sweep), static_cast<float>(8 + 2 * height),
                         static_cast<float>(10 * std::cos(time / 4.0)));
    camera.up_.x_ = static_cast<float>(std::sin(((frame - 1) / 60.0) / 400.0));
    camera.LookAt(static_cast<float>(-8 * sweep), 0, static_cast<float>(-8 * height));
    if (fullMatrices) {
        VisitColumnHeights(grid, frame, [&](std::size_t slot, float y) {
            grid.matrices_[slot][13] = y;
        });
        grid.mesh_->SetMatrices(grid.matrices_);
    } else {
        VisitColumnHeights(grid, frame, [&](std::size_t slot, float y) {
            grid.translations_[slot].y_ = y;
        });
        grid.mesh_->SetTranslations(grid.translations_);
    }
}

/**
 * @brief Compare matrix and origin writes using the same poses and preallocated capacity.
 * @param grid Animated columns providing the input transforms and seeds.
 */
void BenchmarkColumnMatrixWrites(DynamicGrid& grid) {
    using Detail::ReadbackProfile;
    constexpr std::size_t kSamples = 100;
    constexpr unsigned    kWarmup  = 7;
    const auto&           mesh     = *grid.mesh_;
    InstancedMesh         individual{mesh.GetGeometry(), mesh.material_, mesh.Capacity()};
    InstancedMesh         bulk{mesh.GetGeometry(), mesh.material_, mesh.Capacity()};
    InstancedMesh         translated{mesh.GetGeometry(), mesh.material_, mesh.Capacity()};
    translated.SetMatrices(grid.matrices_);
    std::array<std::array<double, kSamples>, 3> timings{};

    // Time individual matrices, bulk matrices and bulk translations in output-column order.
    const auto measure = [&](std::size_t mode) {
        const auto start = ReadbackProfile::Clock::now();
        if (mode == 2) {
            translated.SetTranslations(grid.translations_);
        } else if (mode == 1) {
            bulk.SetMatrices(grid.matrices_);
        } else {
            for (std::size_t i = 0; i < grid.matrices_.size(); ++i) {
                individual.SetMatrixAt(i, grid.matrices_[i]);
            }
        }
        return ReadbackProfile::Elapsed(start);
    };
    for (std::size_t sample = 0; sample < kWarmup + kSamples; ++sample) {
        VisitColumnHeights(grid, static_cast<unsigned>(sample % kSamples) + 1,
            [&](std::size_t slot, float y) {
                grid.matrices_[slot][13]    = y;
                grid.translations_[slot].y_ = y;
            });
        // Each writer takes turns going first. Pose generation is outside all write timings.
        for (std::size_t order = 0; order < timings.size(); ++order) {
            const auto mode    = (sample + order) % timings.size();
            const auto elapsed = measure(mode);
            if (sample >= kWarmup) {
                timings[mode][sample - kWarmup] = elapsed;
            }
        }
    }
    for (std::size_t i = 0; i < grid.matrices_.size(); ++i) {
        if (individual.GetMatrixAt(i) != grid.matrices_[i] ||
            bulk.GetMatrixAt(i) != grid.matrices_[i] ||
            translated.GetMatrixAt(i) != grid.matrices_[i]) {
            throw std::runtime_error("Official instancing matrix writers produced different output");
        }
    }
    for (auto& samples : timings) {
        std::ranges::sort(samples);
    }
    constexpr auto median = kSamples / 2 - 1;
    std::cout << "  " << grid.matrices_.size() << " instance updates p50 "
              << timings[0][median] << " ms individual matrices, "
              << timings[1][median] << " ms bulk matrices, "
              << timings[2][median] << " ms bulk translations\n";
}

/**
 * @brief Match the example's neutral tone curve and display encoding.
 */
constexpr OutputTransform kDynamicOutput{
    .tone_mapping_ = ToneMapping::NEUTRAL, .srgb_ = true, .srgb_before_resolve_ = true};

}  // namespace

/**
 * @brief Capture all official dynamic instancing poses after updating the room probe.
 * @param renderer Native backend used for both the room capture and the grid.
 * @param texture Path to the original edge3.jpg.
 * @param standalone Select the independent scene rather than the linear View control.
 * @param fullMatrices Reproduce the same movement by replacing entire matrices.
 * @return Image sheet from the fixed pre-transition sequence.
 */
Image CaptureOfficialInstancingDynamic(
    Isolated& renderer, const std::filesystem::path& texture, bool standalone, bool fullMatrices) {
    Scene room;
    ConfigureRoom(room);
    Scene scene;
    auto grid = ConfigureGrid(scene, texture);
    const auto target = std::make_shared<CubeRenderTarget>(256, true);
    const CubeCamera probe{0.1f, 100, target};
    scene.environment_ = target->GetEnvironment();
    probe.Update(renderer, room);
    PerspectiveCamera camera{60, 0.1f, 100};
    const SceneView view{scene, camera};
    return CaptureOfficialFrames(renderer, view,
        [&](unsigned frame) { SetDynamicPose(grid, camera, frame, fullMatrices); },
        kOfficialCaptureFrames, kDynamicOutput, standalone);
}

/**
 * @brief Measure the animated grid on the same device that publishes its room capture.
 * @param options Device selection and backend configuration.
 * @param texture Path to the original edge3.jpg.
 * @param standalone Select the independent scene rather than the linear View control.
 * @param fullMatrices Reproduce the same movement by replacing entire matrices.
 */
void BenchmarkOfficialInstancingDynamic(
    const IsolatedOptions&       options,
    const std::filesystem::path& texture,
    bool                         standalone,
    bool                         fullMatrices) {
    Scene room;
    ConfigureRoom(room);
    Scene scene;
    auto grid = ConfigureGrid(scene, texture);
    const auto target = std::make_shared<CubeRenderTarget>(256, true);
    const CubeCamera probe{0.1f, 100, target};
    scene.environment_ = target->GetEnvironment();
    PerspectiveCamera camera{60, 0.1f, 100};
    const SceneView view{scene, camera};
    BenchmarkOfficialFrames(options, view,
        [&](unsigned frame) { SetDynamicPose(grid, camera, frame, fullMatrices); }, kDynamicOutput,
        [&](Detail::Device& device, Detail::Compositor& compositor) {
            device.Update(compositor.BuildCube(probe, room, {0, 0, 0, 1}));
            compositor.Finish(true);
        }, standalone);
    BenchmarkColumnMatrixWrites(grid);
}

}  // namespace XOS::Nerion::test

/**
 * @file scatter-tests.cc
 * @brief Measure runtime edits and capture single-scattering test slabs for Blender.
 */

#include "scatter-tests.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"
#include "../../common/json/nlohmann/json.hpp"

#include <algorithm>

#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <memory>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Eighteen independent publications from a single editable volume graph.
 */
struct ScatterGrid {
    /**
     * @brief Black world with a single directional light illuminating all the slabs.
     */
    Scene scene_;

    /**
     * @brief Common scale for both the small trace image and the HD playback.
     */
    OrthographicCamera camera_{-6, 6, 3.375f, -3.375f};

    /**
     * @brief Shared node pool reused across edits.
     */
    ShaderGraph graph_;

    /**
     * @brief Common scattering closure.
     */
    ShaderNodeId fog_;

    /**
     * @brief Published grid type, including the explicit source coefficient case.
     */
    VolumeGrid kind_;

    /**
     * @brief Last mixed root, restored after replacing the volume terminal per frame.
     */
    ShaderNodeId mixed_root_{};

    /**
     * @brief Linked emission vector or scalar temperature retained across graph edits.
     */
    ShaderLink source_{};

    /**
     * @brief Final coefficients reused to restore the last emission frame bit-for-bit.
     */
    glm::vec3 last_scatter_{}, last_source_{};

    /**
     * @brief Second spectral lobe in the mixed column of the phase audit.
     */
    ShaderNodeId droplets_{
        graph_.VolumeScatterNode(Color{0.08f, 0.88f, 0.45f}, 0.65f, ScatterPhase::Mie(20.f))};

    /**
     * @brief Cycle the angular model while changing density during playback.
     */
    bool phases_{};

    /**
     * @brief Last slab, used for runtime density changes.
     */
    std::shared_ptr<Mesh> animated_;

    /**
     * @brief Construct direct, Mix Shader and Add Shader rows before submitting the sun.
     * @param kind Select the scattering model and independent emission controls.
     * @param live Keep the real-time sun collinear with the camera.
     * @param sunEnabled Include a directional light in the volume test.
     */
    explicit ScatterGrid(VolumeGrid kind, bool live, bool sunEnabled = true)
        : fog_(
              kind == VolumeGrid::PRINCIPLED     ? graph_.PrincipledVolumeNode()
              : kind == VolumeGrid::COEFFICIENTS ? graph_.VolumeCoefficientsNode()
                                                 : graph_.VolumeScatterNode()),
          kind_(kind),
          phases_(kind == VolumeGrid::PHASES || kind == VolumeGrid::COEFFICIENTS) {
        scene_.SetHighQualityRendering(true);
        scene_.SetSsaa({.samples_ = 1});
        scene_.SetMsaaSamples(1);
        scene_.SetPostEffects({});
        scene_.SetScreenSpaceAmbientOcclusion(std::nullopt);
        scene_.SetScreenSpaceIndirectLight(std::nullopt);
        scene_.SetScreenSpaceReflections(std::nullopt);
        scene_.background_ = Color{0, 0, 0, 1};
        camera_.position_.Set(0, 0, 4);
        /*
         * Keep the same absorber, geometry and density in both grids.
         * Only the last column has the extra Mie branch in the phase audit.
         */
        if (kind_ == VolumeGrid::PRINCIPLED) {
            source_ = graph_.Sum(0.f, 0.f);
            graph_.Connect(source_.first, source_.second, fog_, "temperature");
        } else if (kind_ == VolumeGrid::COEFFICIENTS) {
            source_ = graph_.Xyz(0.f, 0.f, 0.f);
            graph_.Connect(source_.first, source_.second, fog_, "emission");
        }
        const auto absorber = graph_.VolumeAbsorptionNode(Color{0.5f, 0.8f, 0.3f}, 0.5f);
        const auto layer =
            kind_ == VolumeGrid::PRINCIPLED
                ? graph_.VolumeCoefficientsNode(0.08f, glm::vec3{0.05f, 0.16f, 0.09f})
                : absorber;
        const std::array rows{
            fog_, graph_.MixShader(fog_, absorber, 0.35f), graph_.AddShader(fog_, absorber)};
        const auto       mixed = graph_.MixShader(fog_, droplets_, 0.36f);
        const std::array mixedRows{
            mixed, graph_.MixShader(mixed, absorber, 0.35f), graph_.AddShader(mixed, absorber)};
        /**
         * @brief Distinct tints reveal swapped draws or missing spectral weights.
         */
        constexpr Color kPalette[]{
            {0.95f, 0.33f, 0.18f},
            {0.89f, 0.57f,  0.1f},
            {0.35f, 0.85f, 0.23f},
            {0.18f, 0.61f, 0.95f},
            {0.55f,  0.3f, 0.94f},
            {0.93f, 0.42f,  0.7f}
        };
        for (unsigned y = 0; y < 3; ++y) {
            const auto box = std::make_shared<BoxGeometry>(1.75f, 1.75f, 0.5f * (1u << y));
            graph_.SetVolume(rows[y]);
            for (int x = 0; x < 6; ++x) {
                if (kind_ == VolumeGrid::PRINCIPLED) {
                    SetPrincipled(x, y, kPalette[x]);
                    if (x == 5 && y != 0) {
                        mixed_root_ = y == 2 ? graph_.AddShader(fog_, layer)
                                             : graph_.MixShader(fog_, layer, 0.35f);
                        graph_.SetVolume(mixed_root_);
                    }
                } else if (kind_ == VolumeGrid::COEFFICIENTS) {
                    /*
                     * The upper-left box emits in a vacuum. Lower rows also
                     * exercise a zero scattering channel and an absorption-only
                     * branch while other columns cover all angular models.
                     */
                    const glm::vec3 tint{kPalette[x].r_, kPalette[x].g_, kPalette[x].b_};
                    const auto      absorption = x == 0 ? glm::vec3{} : (1.f - tint) * 0.27f;
                    last_scatter_              = (x == 0 && y < 2) ? glm::vec3{} : tint * 0.60f;
                    last_source_ = glm::vec3{tint.b, tint.r, tint.g} * (x == 0 ? 0.38f : 0.14f);
                    graph_.Set(fog_, "absorption", absorption);
                    SetCoefficients(1.f);
                } else {
                    graph_.Set(fog_, "color", kPalette[x]);
                    graph_.Set(fog_, "density", 0.85f);
                }
                if (phases_) {
                    /**
                     * @brief Single distributions followed by a Draine and Mie mixture.
                     */
                    constexpr const char* kModels[]{
                        "HENYEY_GREENSTEIN",
                        "RAYLEIGH",
                        "DRAINE",
                        "FOURNIER_FORAND",
                        "MIE",
                        "DRAINE"};
                    /**
                     * @brief Three small droplet ranges, with the fourth fit in the mixed column.
                     */
                    constexpr float kDiameter[]{0.075f, 0.7f, 2.5f};
                    graph_.Set(fog_, "phase", std::string{kModels[x]});
                    graph_.Set(fog_, "anisotropy", x == 0 ? -0.25f : 0.34f);
                    graph_.Set(fog_, "alpha", 0.75f);
                    graph_.Set(fog_, "ior", 1.33f);
                    graph_.Set(fog_, "backscatter", 0.1f);
                    graph_.Set(fog_, "diameter", kDiameter[y]);
                    if (x == 5) {
                        /*
                         * Two coefficients or one explicit node plus a second
                         * angular model keep the reference closure count bounded.
                         */
                        mixed_root_ = kind_ == VolumeGrid::COEFFICIENTS
                                          ? (y == 2 ? graph_.AddShader(fog_, droplets_) : mixed)
                                          : mixedRows[y];
                        graph_.SetVolume(mixed_root_);
                    }
                } else if (kind_ == VolumeGrid::SCATTER) {
                    graph_.Set(fog_, "anisotropy", 0.18f * x - 0.4f);
                }
                animated_ = scene_.CreateChild<Mesh>(box, graph_.Compile());
                animated_->position_.Set(2.f * x - 5.f, 2.f - 2.f * y, 0);
            }
        }
        /*
         * Probe the continuous density away from the forward pole in the
         * path tracer. The collinear raster capture also has an analytic HG control.
         */
        if (!sunEnabled) {
            return;
        }
        auto& sun = scene_.CreateChild<DirectionalLight>(Color{1, 1, 1}, 4.5f)->position_;
        if (kind_ != VolumeGrid::SCATTER && !live) {
            sun.Set(std::sqrt(0.51f), 0, -0.7f);
        } else {
            sun.Set(0, 0, -1);
        }
    }

    /**
     * @brief Change the optical and thermal inputs of one reusable closure.
     * @param column Select vacuum, missing temperature, authored temperature or a tinted slab.
     * @param row Vary thickness and composition while retaining the spectral controls.
     * @param tint Scattering albedo for the current column.
     */
    void SetPrincipled(unsigned column, unsigned row, Color tint) {
        /*
         * The center two vacuum columns differ only in the temperature
         * attribute name. The last three columns also scatter direct light.
         */
        constexpr float kTemperatures[]{1000.f, 1800.f, 1800.f, 0.f, 2600.f, 3800.f};
        constexpr float kIntensity[]{1.f, 0.45f, 0.45f, 0.f, 0.21f, 0.06f};
        graph_.Set(source_, "value", kTemperatures[column]);
        graph_.Set(fog_, "temperatureAttribute", std::string{column == 1 ? "temperature" : ""});
        graph_.Set(fog_, "densityAttribute", std::string{column == 4 ? "mist" : "density"});
        graph_.Set(fog_, "colorAttribute", std::string{column == 3 ? "mist_tint" : ""});
        graph_.Set(fog_, "density", column < 3 ? 0.f : 0.5f);
        graph_.Set(fog_, "color", column == 1 ? Color{0.35f, 0.85f, 0.23f} : tint);
        graph_.Set(fog_, "anisotropy", column < 3 ? 0.f : 0.2f * column - 0.83f);
        graph_.Set(fog_, "absorptionColor", Color{0.04f, 0.25f, 0.16f});
        graph_.Set(fog_, "emissionStrength", column == 3 ? 0.16f : column >= 4 ? 0.07f : 0.f);
        graph_.Set(fog_, "emissionColor", Color{0.2f, 0.65f, 1.f});
        graph_.Set(fog_, "blackbodyIntensity", kIntensity[column]);
        graph_.Set(
            fog_,
            "blackbodyTint",
            column < 3 ? Color{1, 1, 1} : Color{0.58f, 0.78f, 1.f - 0.16f * row});
    }

    /**
     * @brief Mutate a vector socket and its independent upstream emission producer.
     * @param fraction Fraction of each transport coefficient for the current frame.
     */
    void SetCoefficients(float fraction) {
        graph_.Set(fog_, "scatter", last_scatter_ * fraction);
        graph_.Set(source_, "x", last_source_.x * fraction);
        graph_.Set(source_, "y", last_source_.y * fraction);
        graph_.Set(source_, "z", last_source_.z * fraction);
    }

    /**
     * @brief Publish only a change in the upstream source, retaining the same volume laws.
     * @param enabled Restore the original source or set all of its components to zero.
     */
    void EnableSource(bool enabled) {
        if (kind_ == VolumeGrid::PRINCIPLED) {
            graph_.Set(source_, "value", enabled ? 3800.f : 0.f);
            animated_->SetMaterial(graph_.Compile());
            return;
        }
        const auto value = enabled ? last_source_ : glm::vec3{};
        graph_.Set(source_, "x", value.x);
        graph_.Set(source_, "y", value.y);
        graph_.Set(source_, "z", value.z);
        animated_->SetMaterial(graph_.Compile());
    }

    /**
     * @brief Change only the field name while the linked thermal source remains hot.
     * @param named Request an unavailable grid instead of the constant multiplier.
     */
    void UseTemperatureField(bool named) {
        graph_.Set(fog_, "temperatureAttribute", std::string{named ? "heat" : ""});
        animated_->SetMaterial(graph_.Compile());
    }

    /**
     * @brief Change only the active phase, preserving all coefficients on both branches.
     * @param name Blender phase identifier.
     */
    void SetPhase(const char* name) {
        graph_.Set(fog_, "phase", std::string{name});
        animated_->SetMaterial(graph_.Compile());
    }

    /**
     * @brief Replace the last immutable publication for the next frame.
     * @param fraction Fraction of the authored fog density.
     */
    void Edit(float fraction) {
        if (kind_ == VolumeGrid::PRINCIPLED) {
            graph_.Set(source_, "value", 3800.f * fraction);
            graph_.Set(fog_, "density", 0.5f * fraction);
            graph_.Set(fog_, "emissionStrength", 0.07f * fraction);
            /*
             * A fractional thermal intensity at zero kelvin retains the
             * constant part of the fourth-power interpolation. Disable it
             * explicitly to request a completely empty final slab.
             */
            graph_.Set(fog_, "blackbodyIntensity", 0.06f * fraction);
            graph_.Set(fog_, "temperatureAttribute", std::string{fraction < 0.25f ? "heat" : ""});
            graph_.SetVolume(fraction < 0.5f ? fog_ : mixed_root_);
        } else if (kind_ == VolumeGrid::COEFFICIENTS) {
            SetCoefficients(fraction);
            graph_.SetVolume(fraction < 0.5f ? fog_ : mixed_root_);
        } else {
            graph_.Set(fog_, "density", 0.85f * fraction);
        }
        if (phases_) {
            graph_.Set(droplets_, "density", 0.65f * fraction);
            graph_.Set(fog_, "phase", std::string{fraction < 0.5f ? "RAYLEIGH" : "DRAINE"});
        }
        animated_->SetMaterial(graph_.Compile());
    }
};

/**
 * @brief Capture native linear RGBA8 and time full camera frames with live graph edits.
 * @param grid Frozen input and the live graph of the final placement.
 * @param target Real-time renderer with a single sample per pixel.
 * @param output Native result stream.
 * @throws std::runtime_error On missing lighting, incorrect blend, stale material or PSO rebuild.
 */
void Playback(ScatterGrid& grid, auto& target, std::ofstream& output) {
    target.UseLinearOutput();
    const auto frame = target.RenderToImage(grid.scene_, grid.camera_);
    if (frame.size_ != PixelSize{1280, 720} || frame.pixels_.size() != 1280 * 720 * 4) {
        throw std::runtime_error("Invalid volume playback extent");
    }
    output.write(
        reinterpret_cast<const char*>(frame.pixels_.data()),
        static_cast<std::streamsize>(frame.pixels_.size()));
    const auto builds = target.ForwardPipelineBuildCount();
    if (grid.kind_ == VolumeGrid::COEFFICIENTS || grid.kind_ == VolumeGrid::PRINCIPLED) {
        grid.EnableSource(false);
        const auto dark = target.RenderToImage(grid.scene_, grid.camera_);
        const auto last = 4 * (576 * 1280 + 1173);
        if (dark.pixels_.at(last) + 10 >= frame.pixels_.at(last)) {
            throw std::runtime_error("Live emission edit did not reach the forward pass");
        }
        grid.EnableSource(true);
        if (grid.kind_ == VolumeGrid::PRINCIPLED) {
            /*
             * EEVEE treats the missing temperature grid as zero. Restore
             * just the field name and expect the original hot frame again.
             */
            grid.UseTemperatureField(true);
            const auto missing = target.RenderToImage(grid.scene_, grid.camera_);
            grid.UseTemperatureField(false);
            const auto hot = target.RenderToImage(grid.scene_, grid.camera_);
            if (missing.pixels_ != dark.pixels_ || hot.pixels_ != frame.pixels_) {
                throw std::runtime_error("Stale forward temperature field after a name-only edit");
            }
        }
    }
    if (grid.phases_) {
        grid.SetPhase("RAYLEIGH");
        const auto changed = target.RenderToImage(grid.scene_, grid.camera_);
        const auto last    = 4 * (576 * 1280 + 1173);
        if (changed.pixels_.at(last) >= frame.pixels_.at(last)) {
            throw std::runtime_error("Phase-only edit did not remove the forward Draine peak");
        }
    }
    grid.Edit(0);
    const auto empty = target.RenderToImage(grid.scene_, grid.camera_);
    /**
     * @brief Timed material publications and completed offscreen frames per replay.
     */
    constexpr int kFrames = 60;
    const auto    start   = std::chrono::steady_clock::now();
    for (int i = 1; i <= kFrames; ++i) {
        grid.Edit(static_cast<float>(i) / kFrames);
        target.RenderOffscreenAndWait(grid.scene_, grid.camera_);
    }
    const auto elapsed  = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    const auto restored = target.RenderToImage(grid.scene_, grid.camera_);
    if (target.ForwardPipelineBuildCount() != builds || empty.pixels_ == frame.pixels_ ||
        restored.pixels_ != frame.pixels_) {
        throw std::runtime_error("Unstable scatter playback or stale density");
    }
    if (grid.kind_ == VolumeGrid::SCATTER) {
        /*
         * At the final column g=0.5. The first row has no absorption and
         * a half-unit chord, so both sides together travel exactly half a unit.
         */
        const auto  index                   = 4 * (147 * 1280 + 1173);
        const float depth                   = 0.93f * 0.85f * 0.5f;
        const float phase                   = 4.5f * 6.f / (4.f * std::numbers::pi_v<float>);
        const float expected                = phase * -std::expm1(-depth);
        grid.scene_.volume_shadows_enabled_ = true;
        const auto  shadow                  = target.RenderToImage(grid.scene_, grid.camera_);
        const float shadowed                = phase * depth * std::exp(-depth);
        if (std::abs(shadow.pixels_.at(index) / 255.f - shadowed) > 0.01f ||
            target.ForwardPipelineBuildCount() != builds) {
            throw std::runtime_error("Invalid volume self-shadow or extra pipeline");
        }
        if (std::abs(frame.pixels_[index] / 255.f - expected) > 0.01f ||
            frame.pixels_[index + 3] != 255) {
            throw std::runtime_error(
                "Incorrect collinear sun or alpha " + std::to_string(frame.pixels_[index]));
        }
    }
    std::cout << kFrames << " volume edits at 1280x720, " << kFrames / elapsed.count()
              << " fps, 0 PSO rebuilds\n";
}

}

/**
 * @brief Capture a grid of active volume graphs on one explicitly selected device.
 * @param backend Native raster adapter or automatic for Dawn and path tracing.
 * @param trace Required path device for a path-traced capture.
 * @param dawn Use native WebGPU rasterization.
 * @param angle Optional ANGLE directory for GLES.
 * @param directory Destination for the native frame and the reference scene.
 * @param benchmarkSamples Enable the larger trace benchmark at this sample count, or zero for the
 * audit.
 * @param kind Volume closure family exercised by the grid.
 * @throws std::exception For invalid rendering, stale edits or failed export.
 */
void WriteScatterFrames(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory,
    unsigned                     benchmarkSamples,
    VolumeGrid                   kind) {
    std::filesystem::create_directories(directory);
    const bool  live   = dawn || backend != Backend::AUTOMATIC;
    const bool  phases = kind != VolumeGrid::SCATTER;
    ScatterGrid grid{kind, live};
    Renderer    tracer;
    tracer.options_.backend_ = trace;
    const int      scale     = live ? 8 : benchmarkSamples ? 4 : 1;
    const auto     pixels    = 160u * 90u * scale * scale;
    const unsigned samples   = live               ? 16u
                               : benchmarkSamples ? benchmarkSamples
                               : phases           ? 256u
                                                  : 128u;
    tracer.SetSize(160 * scale, 90 * scale);
    tracer.SetSampling(samples, 1);
    auto snapshot = Detail::CaptureTraceScene(grid.scene_, grid.camera_, tracer.options_);
    Detail::PrepareTraceGeometry(snapshot, {});
    Detail::WritePacket(directory, snapshot, tracer.options_, nullptr, 1.f, &grid.scene_);
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(directory / "native.bin", std::ios::binary);
    if (dawn) {
#if defined(NXR_RENDER_HAS_DAWN)
        WebGpuRenderer renderer{1280, 720, 1};
        Playback(grid, renderer, output);
#else
        throw std::runtime_error("Dawn is disabled");
#endif
    } else if (live) {
        RealtimeRenderer renderer{
            1280, 720, {.backend_ = backend, .angle_library_directory_ = angle}
        };
        if (renderer.GetBackend() != backend) {
            throw std::runtime_error("Unexpected volume raster adapter");
        }
        Playback(grid, renderer, output);
    } else {
        const auto capture = [&](bool reuse) {
            const auto frame = tracer.Render(grid.scene_, grid.camera_);
            if (!frame || !frame.device_ || frame.denoised_ ||
                frame.sampling_.paths_ != std::uint64_t(pixels) * samples ||
                frame.backend_ != trace || frame.gpu_integration_ != (trace != TraceBackend::CPU) ||
                frame.acceleration_reused_ != reuse || frame.linear_pixels_.size() != pixels) {
                throw std::runtime_error("Invalid scattering trace " + frame.error_);
            }
            return frame;
        };
        /*
         * Mirror compare.py's five warm trials. Exclude file I/O and
         * graph edits, but keep all synchronous device work and readback.
         */
        using Clock                   = std::chrono::steady_clock;
        const auto            begin   = Clock::now();
        const auto            initial = capture(false);
        const auto            warmup  = std::chrono::duration<double>(Clock::now() - begin).count();
        std::array<double, 5> times{};
        for (auto& seconds : times) {
            const auto                  start   = Clock::now();
            [[maybe_unused]] const auto current = capture(true);
            seconds = std::chrono::duration<double>(Clock::now() - start).count();
        }
        nlohmann::json measurements{
            {        "trials",                    times},
            {         "paths", initial.sampling_.paths_},
            {"gpuIntegration", initial.gpu_integration_},
            {        "warmup",                   warmup},
            {        "device",   initial.device_->name_}
        };
        std::ranges::sort(times);
        const double median    = times[times.size() / 2];
        measurements["median"] = median;
        const auto save        = [&](const char* name, const nlohmann::json& value) {
            std::ofstream report;
            report.exceptions(std::ios::badbit | std::ios::failbit);
            report.open(directory / name);
            report << value;
            report.close();
        };
        save("native-trials.json", measurements);
        save("native.txt", median);
        std::cout << initial.device_->name_ << " native volume median " << median << " s\n";
        static_assert(sizeof(Color) == 4 * sizeof(float));
        output.write(
            reinterpret_cast<const char*>(initial.linear_pixels_.data()),
            static_cast<std::streamsize>(initial.linear_pixels_.size() * sizeof(Color)));
        if ((kind == VolumeGrid::COEFFICIENTS || kind == VolumeGrid::PRINCIPLED) &&
            !benchmarkSamples) {
            grid.EnableSource(false);
            const auto dark = capture(true);
            const auto last = 72 * 160 + 146;
            if (!(dark.linear_pixels_.at(last).r_ + 0.05f < initial.linear_pixels_.at(last).r_)) {
                throw std::runtime_error("Live emission edit did not reach the transport kernel");
            }
            grid.EnableSource(true);
            if (kind == VolumeGrid::PRINCIPLED) {
                /*
                 * Cycles keeps the multiplier one for a missing grid.
                 * The geometry must remain reusable across either edit.
                 */
                grid.UseTemperatureField(true);
                const auto missing = capture(true);
                if (missing.linear_pixels_.at(last).r_ != initial.linear_pixels_.at(last).r_) {
                    throw std::runtime_error(
                        "Unavailable grid replaced authored trace temperature");
                }
                grid.UseTemperatureField(false);
            }
        }
        if (grid.phases_ && !benchmarkSamples) {
            grid.SetPhase("RAYLEIGH");
            /*
             * Average the same 14 by 14 interior used by the reference audit.
             * A phase-only edit must reduce the forward peak at fixed optical depth.
             */
            const auto changed = capture(true);
            float      change  = 0.f;
            for (unsigned y = 65; y < 79; ++y) {
                for (unsigned x = 139; x < 153; ++x) {
                    const auto pixel = y * 160 + x;
                    change += initial.linear_pixels_[pixel].r_ - changed.linear_pixels_[pixel].r_;
                }
            }
            if (!(change > 0.01f * 14 * 14)) {
                throw std::runtime_error("Stale angular mixture after a phase-only edit");
            }
        }
        grid.Edit(0);
        const auto clear = capture(true);
        const auto index = 72 * scale * 160 * scale + 146 * scale;
        if (!(initial.linear_pixels_[index].r_ > (phases ? 0.001f : 0.1f) &&
              clear.linear_pixels_[index].r_ == 0)) {
            throw std::runtime_error("Invalid scattering edit on retained acceleration structure");
        }
    }
    output.close();
}

/**
 * @brief Capture source radiance with no sun at three successive volume depths.
 * @param trace Path device on which to integrate the original grid.
 * @param directory Parent of the three independent Blender input packets and native frames.
 * @throws std::exception On an invalid integration result or failed export.
 */
void WriteEmissionFrames(TraceBackend trace, const std::filesystem::path& directory) {
    ScatterGrid grid{VolumeGrid::COEFFICIENTS, false, false};
    Renderer    tracer;
    tracer.options_.backend_ = trace;
    tracer.SetSize(160, 90);
    for (unsigned depth = 0; depth <= 2; ++depth) {
        const auto folder = directory / std::to_string(depth);
        std::filesystem::create_directories(folder);
        tracer.SetSampling(512, depth);
        auto snapshot = Detail::CaptureTraceScene(grid.scene_, grid.camera_, tracer.options_);
        Detail::PrepareTraceGeometry(snapshot, {});
        Detail::WritePacket(folder, snapshot, tracer.options_, nullptr, 1.f, &grid.scene_);
        const auto frame = tracer.Render(grid.scene_, grid.camera_);
        if (!frame || !frame.device_ || frame.backend_ != trace || frame.denoised_ ||
            frame.sampling_.paths_ != 160 * 90 * 512 || frame.linear_pixels_.size() != 160 * 90) {
            throw std::runtime_error("Invalid emission depth capture " + frame.error_);
        }
        static_assert(sizeof(Color) == 4 * sizeof(float));
        std::ofstream output;
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output.open(folder / "native.bin", std::ios::binary);
        output.write(
            reinterpret_cast<const char*>(frame.linear_pixels_.data()),
            static_cast<std::streamsize>(frame.linear_pixels_.size() * sizeof(Color)));
        output.close();
    }
}

}

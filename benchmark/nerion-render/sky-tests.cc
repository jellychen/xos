/**
 * @file sky-tests.cc
 * @brief Verify physical daylight in Z-up node coordinates and Y-up scene coordinates.
 */

#include "sky-tests.h"
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/scene/image-sampler.h"
#include "../../components/nerion-render/svm/nodes/preetham-sky.h"
#include "../../components/nerion-render/svm/object-binding.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Compare scene-linear samples with a mixed absolute and relative error bound.
 * @param actual Rendered linear RGB, possibly above the half-float range.
 * @param expected Independently obtained comparison sample.
 * @param limit Error budget on each channel.
 * @param label Rendering route used to obtain this sample.
 * @throws std::runtime_error On nonfinite or inaccurate results.
 */
void CheckSample(glm::vec3 actual, glm::vec3 expected, float limit, const char* label) {
    for (unsigned i = 0; i < 3; ++i) {
        const float tolerance = limit * std::max(1.f, std::abs(expected[i]));
        if (!(std::abs(actual[i] - expected[i]) <= tolerance)) {
            throw std::runtime_error(
                std::string{label} + " channel " + std::to_string(i) + " expected " +
                std::to_string(expected[i]) + ", got " + std::to_string(actual[i]));
        }
    }
}

/**
 * @brief Sample four analytic skies before the environment atlas limits their dynamic range.
 * @throws std::runtime_error On any disagreement with an orthographic world ray.
 */
void CheckAnalyticSky() {
    /*
     * Blender 5.1.2 Cycles CPU, unlinked PREETHAM Vector in World,
     * orthographic camera pointing along each ray, one sample, no denoise,
     * unit Background strength, 32-bit linear EXR. The last model stresses
     * the near-horizontal exponential at the lower turbidity bound.
     */
    const auto sample = [](glm::vec3 sun, float haze, glm::vec3 ray, glm::vec3 expected) {
        const Detail::PreethamSky sky{sun, haze};
        CheckSample(sky.Evaluate(ray, false), expected, 1.e-4f, "Cycles sky");
    };
    sample({0, 0, 1}, 2.2f, {0, 0, 1}, {0.85196614f, 1.1270735f, 1.7544769f});
    sample({0, 0, 1}, 2.2f, {0, 0, -1}, {0.84923196f, 0.82687783f, 0.98620021f});
    sample({0, 0, 1}, 2.2f, {1, 0, 0}, {0.80352747f, 0.76033628f, 0.95251447f});
    constexpr glm::vec3 kSun{0.36f, 0.48f, 0.8f};
    sample(kSun, 4.f, {0, 0, 1}, {0.49573809f, 0.74668235f, 1.3357872f});
    sample(kSun, 4.f, {0, 1, 0}, {0.76560962f, 0.63393766f, 0.64749408f});
    sample(kSun, 4.f, {0, 0.8f, 0.6f}, {0.80380708f, 1.0183921f, 1.5431855f});
    sample(kSun, 4.f, {-0.48f, 0.8f, 0.36f}, {0.49646169f, 0.65717942f, 0.93184721f});
    sample({-0.48f, 0.8f, 0.36f}, 10.f, kSun, {0.64825428f, 0.65392029f, 0.62703127f});
    sample(kSun, 1.f, {0, 0, 1}, {0.04775509f, 0.07386675f, 0.15285374f});
    sample(kSun, 1.f, {1, 0, 0}, {3.2249477e30f, 2.8285911e30f, 3.4153557e30f});
}

/**
 * @brief Compare every texel of the specialized sky against the directional graph evaluator.
 * @throws std::runtime_error If hoisting angle computations changes the radiance.
 */
void CheckPanorama() {
    constexpr PixelSize kSize{257, 129};
    constexpr float     kPi       = std::numbers::pi_v<float>;
    constexpr float     kStrength = 0.75f;
    for (const auto sun : {
             glm::vec3{     0,     0,     1},
             glm::vec3{ 0.36f, 0.48f,  0.8f},
             glm::vec3{-0.48f,  0.8f, 0.36f}
    }) {
        const Detail::PreethamSky fit{sun, 3.75f};
        const auto                map = fit.Panorama(kSize, kStrength);
        for (int y = 0; y < kSize.height_; ++y) {
            const float angle = kPi * ((y + 0.5f) / kSize.height_);
            const float ring  = std::sin(angle);
            for (int x = 0; x < kSize.width_; ++x) {
                const float     longitude = kPi * (2.f * (x + 0.5f) / kSize.width_ - 1.f);
                const glm::vec3 ray{
                    ring * std::cos(longitude), -ring * std::sin(longitude), std::cos(angle)};
                const auto* rgb = map.data() + 3 * (x + y * kSize.width_);
                CheckSample(
                    {rgb[0], rgb[1], rgb[2]},
                    kStrength * fit.Evaluate(ray, false),
                    1.e-4f,
                    "Daylight panorama");
            }
        }
    }
}

/**
 * @brief Check mixed UV and Generated consumers against the analytic sky at the same hit.
 * @throws std::runtime_error If a live direction is replaced with a prefiltered UV value.
 */
void CheckSkyDirections() {
    ShaderGraph               graph;
    const auto                generated = graph.Generated();
    const auto                uv        = graph.Output(generated, "uv");
    const auto                offset    = glm::vec3{-0.25f, -0.625f, 0.3f};
    const auto                moved     = graph.Mapping(uv, offset);
    const auto                mixed     = graph.Mix(generated, moved, 0.25f);
    const auto                sun       = glm::vec3{0.36f, 0.48f, 0.8f};
    const Detail::PreethamSky reference{sun, 4.f};

    /*
     * The thin dimension has a nonzero extent below the minimum
     * texture-space width. Generated Z spans only [0.475, 0.525].
     * Current world positions and the placement do not define this box.
     */
    PlaneGeometry             plane{4.f, 2.f};
    const std::array<Vec3, 4> corners{
        Vec3{-2.f,  1.f,    0.f},
        Vec3{ 2.f,  1.f,    0.f},
        Vec3{-2.f, -1.f, 1.e-6f},
        Vec3{ 2.f, -1.f, 1.e-6f}
    };
    plane.SetPositions(corners);
    const Object3D object;
    Detail::Matrix placement{1.f};
    placement[0][0] = -2.f;
    placement[3][1] = 8.f;
    Detail::ShadingPoint point;
    point.rest_position_ = {-1.f, -0.5f, 0.75e-6f};
    point.position_      = {3.f, -1.f, 4.f};
    point.uv_            = {0.625f, 0.375f};
    const glm::vec3 rest{0.25f, 0.25f, 0.5125f};
    const glm::vec3 mapped = glm::vec3{point.uv_, 0.f} + offset;
    const auto      verify = [&](const ShaderLink& vector, glm::vec3 expected) {
        const auto sky      = graph.SkyTexture(sun, 4.f, vector);
        const auto material = graph.Emission(sky);
        for (const auto forward : {false, true}) {
            auto selected = material.CopyRenderState();
            if (forward && material.ForwardGraph()) {
                selected.ApplyForwardGraph(*material.ForwardGraph());
            }
            Detail::BindObject(
                selected, object, &plane, placement, Detail::Matrix{1.f}, 1, forward);
            const auto& response = selected.Standard()->view_response_;
            if (!response || !response->HasPrograms()) {
                throw std::runtime_error("Sky direction lost its live program");
            }
            const auto actual = response->Evaluate(
                Detail::ViewResponse::EMISSION, {0, 0, 1}, {0, 0, 1}, true, 1.f, {}, {}, point);
            CheckSample(actual, reference.Evaluate(expected, forward), 2.e-5f, "Sky signal");
        }
    };
    verify({}, rest);
    verify(generated, rest);
    verify(moved, mapped);
    verify(mixed, glm::mix(rest, mapped, 0.25f));

    /*
     * A texture-only request may still use UV from the same producer.
     * Generated would need an actual draw and must fail before scheduling.
     */
    (void)graph.Bake(uv.first, uv.second, {4, 4});
    try {
        (void)graph.Bake(generated.first, generated.second, {4, 4});
        throw std::runtime_error("Generated was baked as UV without a mesh");
    } catch (const std::domain_error&) {
        /*
         * A geometry-free bake has no rest positions.
         */
    }
}

/**
 * @brief One editable material shared across cold, warm and rewired test frames.
 */
struct DaylightScene {
    /**
     * @brief Frontal plane covering the film with a non-square rest box and zero Z extent.
     */
    Scene              scene_;
    OrthographicCamera camera_{-16.f / 9.f, 16.f / 9.f, 1, -1, 0.1f, 20.f};

    /**
     * @brief The texture uses its default generated coordinates on the first draw.
     */
    ShaderGraph           graph_;
    ShaderLink            sky_  = graph_.SkyTexture();
    ShaderNodeId          root_ = graph_.EmissionNode(sky_, 0.25f);
    std::shared_ptr<Mesh> mesh_;

    /**
     * @brief Fix the projection and remove unrelated lighting and post effects.
     * @throws std::exception If the initial material cannot be published.
     */
    DaylightScene() {
        camera_.position_.Set(0, 0, 4);
        scene_.SetHighQualityRendering(true);
        scene_.SetSsaa({.samples_ = 1});
        scene_.SetMsaaSamples(1);
        scene_.SetPostEffects({});
        scene_.SetScreenSpaceAmbientOcclusion(std::nullopt);
        scene_.SetScreenSpaceIndirectLight(std::nullopt);
        scene_.SetScreenSpaceReflections(std::nullopt);
        mesh_ = scene_.CreateChild<Mesh>(
            std::make_shared<PlaneGeometry>(4.f, 2.5f), graph_.Compile(root_));
    }

    /**
     * @brief Advance the sun and haze while retaining one graph topology.
     * @param phase Position along the animation in [0, 1].
     * @throws std::exception If an edited frame cannot be published.
     */
    void Edit(float phase) {
        graph_.Set(sky_, "sunDirection", glm::vec3{0.6f * phase, -0.3f * phase, 1.f});
        graph_.Set(sky_, "turbidity", 2.2f + phase * 2.f);
        mesh_->SetMaterial(graph_.Compile(root_));
    }

    /**
     * @brief Connect an explicit copy of the default direction without changing the output.
     * @throws std::exception For a failed link or recompilation.
     */
    void Rewire() {
        const auto coordinates = graph_.Generated();
        graph_.Connect(coordinates.first, coordinates.second, sky_.first, "vector");
        mesh_->SetMaterial(graph_.Compile(root_));
    }

    /**
     * @brief Evaluate three locations away from the silhouette and solar disc.
     * @param width Film width in pixels.
     * @param height Film height in pixels.
     * @param phase Current sun animation fraction.
     * @param forward Select the angular convention of the rasterizer.
     * @param read Read top-down linear RGB by pixel index.
     * @throws std::runtime_error On a wrong rest coordinate or outdated sky uniform.
     */
    template <class Read>
    static void Verify(int width, int height, float phase, bool forward, Read read) {
        const auto                sun = glm::normalize(glm::vec3{0.6f * phase, -0.3f * phase, 1.f});
        const Detail::PreethamSky reference{sun, 2.2f + phase * 2.f};
        for (int i = 1; i <= 3; ++i) {
            const int   x        = width * i / 4;
            const int   y        = height * i / 4;
            const float u        = 0.5f + ((x + 0.5f) / width - 0.5f) * (8.f / 9.f);
            const float v        = 0.5f - ((y + 0.5f) / height - 0.5f) * 0.8f;
            const auto  expected = reference.Evaluate({u, v, 0.5f}, forward) * 0.25f;
            CheckSample(read(y * width + x), expected, forward ? 0.006f : 0.005f, "Generated sky");
        }
    }
};

/**
 * @brief Render synchronized full-resolution frames while changing both daylight parameters.
 * @tparam Target Native raster or WebGPU renderer.
 * @param renderer Adapter with a fixed 1280 by 720 single-sample target.
 * @param stream Optional capture destination outside the timing interval.
 * @throws std::runtime_error If a parameter edit is stale or rebuilds the pipeline.
 */
template <class Target>
void RenderDaylight(Target& renderer, std::ofstream& stream) {
    DaylightScene film;
    renderer.UseLinearOutput();
    const auto validate = [&](float phase) {
        const auto image = renderer.RenderToImage(film.scene_, film.camera_);
        if (image.size_ != PixelSize{1280, 720} || image.pixels_.size() != 1280 * 720 * 4) {
            throw std::runtime_error("Sky material did not render at the requested size");
        }
        DaylightScene::Verify(1280, 720, phase, true, [&](int index) {
            const auto* pixel = image.pixels_.data() + 4 * index;
            return glm::vec3{pixel[0], pixel[1], pixel[2]} / 255.f;
        });
        return image;
    };

    /*
     * Check output with readback on each side of the timed section.
     * The measured path still includes editing, graph compilation, draw
     * submission and waiting for each frame to finish on the GPU.
     */
    const auto    initial = validate(0.f);
    const auto    builds  = renderer.ForwardPipelineBuildCount();
    constexpr int kFrames = 60;
    const auto    start   = std::chrono::steady_clock::now();
    for (int frame = 1; frame <= kFrames; ++frame) {
        film.Edit(static_cast<float>(frame) / kFrames);
        renderer.RenderOffscreenAndWait(film.scene_, film.camera_);
    }
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    const auto last    = validate(1.f);
    film.Rewire();
    const auto linked = validate(1.f);
    if (last.pixels_ == initial.pixels_ || last.pixels_ != linked.pixels_) {
        throw std::runtime_error("The explicit and implicit Generated paths disagree");
    }
    if (stream.is_open()) {
        /*
         * Capture linear bytes at the same three phases as the trace
         * integrator. Keep the extra mid-frame readback out of the timing.
         */
        film.Edit(0.5f);
        const auto middle = validate(0.5f);
        for (const auto* image : {&initial, &middle, &last}) {
            stream.write(
                reinterpret_cast<const char*>(image->pixels_.data()),
                static_cast<std::streamsize>(image->pixels_.size()));
        }
    }
    if (renderer.ForwardPipelineBuildCount() != builds) {
        throw std::runtime_error("Changing a sky uniform or wiring Generated rebuilt the PSO");
    }
    std::cout << kFrames << " daylight edits at 1280x720, " << kFrames / seconds.count()
              << " fps, 0 PSO rebuilds\n";
}

/**
 * @brief Exercise implicit and explicit Generated paths while retaining the acceleration structure.
 * @param backend Requested integrator. A fallback fails the test.
 * @param stream Optional destination for scene-linear floating point frames.
 * @throws std::runtime_error If the hit input, traversal reuse or angular convention changes.
 */
void TraceDaylight(TraceBackend backend, std::ofstream& stream) {
    DaylightScene film;
    Renderer      renderer;
    renderer.SetSize(128, 72);
    renderer.SetSampling(4, 1);
    renderer.options_.backend_ = backend;
    const auto validate        = [&](float phase, bool reused) {
        const auto frame = renderer.Render(film.scene_, film.camera_);
        if (!frame || frame.backend_ != backend ||
            frame.gpu_integration_ != (backend != TraceBackend::CPU) ||
            frame.acceleration_reused_ != reused || frame.linear_pixels_.size() != 128 * 72) {
            throw std::runtime_error("Daylight device or acceleration mismatch " + frame.error_);
        }
        if (stream.is_open()) {
            static_assert(sizeof(Color) == 4 * sizeof(float));
            stream.write(
                reinterpret_cast<const char*>(frame.linear_pixels_.data()),
                static_cast<std::streamsize>(frame.linear_pixels_.size() * sizeof(Color)));
        }
        DaylightScene::Verify(128, 72, phase, false, [&](int index) {
            const auto& pixel = frame.linear_pixels_[index];
            return glm::vec3{pixel.r_, pixel.g_, pixel.b_};
        });
    };
    validate(0.f, false);
    film.Edit(0.5f);
    validate(0.5f, true);
    film.Edit(1.f);
    validate(1.f, true);
    if (stream.is_open()) {
        stream.close();
    }
    film.Rewire();
    validate(1.f, true);
    std::cout << "4 daylight frames, 3 traversal reuses\n";
}

}  // namespace

/**
 * @brief Time whole world publication and the unchanged-sky lookup independently.
 * @param atlas Optional binary file for the direct sky's complete filtered atlases.
 * @throws std::ios_base::failure On a failed atlas capture.
 * @throws std::runtime_error On a stale sky, discarded cache or mismatched filtered color.
 */
void MeasureDaylightWorld(const std::filesystem::path& atlas) {
    std::ofstream stream;
    if (!atlas.empty()) {
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.open(atlas, std::ios::binary);
    }
    using Clock                    = std::chrono::steady_clock;
    constexpr std::size_t kCount   = 9;
    constexpr unsigned    kRepeats = 10000;
    ShaderGraph           graph;
    const auto            direct = graph.SkyTexture();
    const auto mapped = graph.SkyTexture({0, 0, 1}, 2.2f, graph.Mapping(graph.Generated()));
    const auto a      = graph.WorldOutput(graph.BackgroundNode(direct));
    const auto b      = graph.WorldOutput(graph.BackgroundNode(mapped));
    std::array<double, kCount> directTimes{}, mappedTimes{}, readTimes{};
    const auto                 elapsed = [](Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    };
    const auto measure =
        [&](const ShaderLink& sky, ShaderNodeId output, float phase, double& time) {
            graph.Set(sky, "sunDirection", glm::vec3{0.6f, -0.3f + phase, 1.f});
            graph.Set(sky, "turbidity", 2.2f + phase * 2.f);
            const auto start = Clock::now();
            const auto world = graph.CompileWorld(output);
            time             = elapsed(start);
            return world;
        };

    /*
     * Force expression evaluation using an identity Mapping node.
     * Alternate the order to share cold-cache costs across both routes.
     * All timings include the same environment convolution and packing.
     */
    for (std::size_t i = 0; i <= kCount; ++i) {
        const float   phase = static_cast<float>(i) / kCount;
        const auto    slot  = i ? i - 1 : 0;
        WorldLighting simple, transformed;
        if (i % 2) {
            simple      = measure(direct, a, phase, directTimes[slot]);
            transformed = measure(mapped, b, phase, mappedTimes[slot]);
        } else {
            transformed = measure(mapped, b, phase, mappedTimes[slot]);
            simple      = measure(direct, a, phase, directTimes[slot]);
        }
        const auto& last  = i % 2 ? transformed : simple;
        const auto  start = Clock::now();
        for (unsigned reuse = 0; reuse < kRepeats; ++reuse) {
            if (graph.CompileWorld().lighting_ != last.lighting_) {
                throw std::runtime_error("Repeated publication filtered an unchanged sky");
            }
        }
        readTimes[slot] = elapsed(start);
        if (stream.is_open() && i) {
            const auto pixels = simple.lighting_->Atlas()->PixelBytes();
            stream.write(
                reinterpret_cast<const char*>(pixels.data()),
                static_cast<std::streamsize>(pixels.size()));
        }
        for (int axis = 0; axis < 3; ++axis) {
            for (float sign : {-1.f, 1.f}) {
                glm::vec3 ray{};
                ray[axis]         = sign;
                const auto sample = [&](const WorldLighting& field) {
                    return Detail::SampleEnvironmentAtlas(
                        *field.lighting_->Atlas(), ray, {0, 0, 0, 1});
                };
                CheckSample(sample(simple), sample(transformed), 1.e-4f, "Filtered sky");
            }
        }
    }
    if (stream.is_open()) {
        stream.close();
    }
    std::ranges::sort(directTimes);
    std::ranges::sort(mappedTimes);
    std::ranges::sort(readTimes);
    std::cout << "World 1024x512 including IBL, median of " << kCount << " edits. Direct "
              << directTimes[kCount / 2] << " ms, identity mapping " << mappedTimes[kCount / 2]
              << " ms, unmodified " << readTimes[kCount / 2] * 1.e6 / kRepeats << " ns\n";
}

/**
 * @brief Compare analytic and filtered skies, then edit a shared world and surface node.
 * @throws std::runtime_error If the fitted spectrum, coordinate frame or snapshot lifetime changes.
 */
void CheckDaylight() {
    CheckAnalyticSky();
    CheckPanorama();
    CheckSkyDirections();
    ShaderGraph         graph;
    constexpr PixelSize kSize{256, 128};
    const auto          sky   = graph.SkyTexture({0.36f, 0.48f, 0.8f}, 4.f);
    const auto          root  = graph.WorldOutput(graph.BackgroundNode(sky));
    const auto          first = graph.CompileWorld(root, kSize);
    if (first.background_ != first.lighting_ || first.background_->UniformRadiance()) {
        throw std::runtime_error("Directional sky should share one visible and incident atlas");
    }
    const auto read = [](const WorldLighting& world, glm::vec3 ray) {
        return Detail::SampleEnvironmentAtlas(*world.background_->Atlas(), ray, {0, 0, 0, 1});
    };
    /*
     * Scene Y maps to +Z at the sky node, and scene -Z to +Y.
     * Use off-axis checkpoints so neither handedness nor a constant
     * panorama can satisfy the angular comparison.
     */
    const auto ray      = glm::vec3{-0.48f, 0.36f, -0.8f};
    const auto original = read(first, ray);
    CheckSample(original, {0.49646169f, 0.65717942f, 0.93184721f}, 0.018f, "World sky");
    CheckSample(
        read(first, {0, 0.6f, -0.8f}), {0.80380708f, 1.0183921f, 1.5431855f}, 0.018f, "World sky");
    const auto surface = graph.EmissionNode(sky);
    (void)graph.Compile(surface);
    graph.Set(sky, "turbidity", 4.f);
    if (graph.CompileWorld(root, kSize).lighting_ != first.lighting_) {
        throw std::runtime_error("An unchanged sky was filtered twice");
    }
    const auto coordinates = graph.Generated();
    graph.Connect(coordinates.first, coordinates.second, sky.first, "vector");
    const auto explicitWorld = graph.CompileWorld(root, kSize);
    CheckSample(read(explicitWorld, ray), original, 0.f, "Explicit world direction");
    (void)graph.Compile(surface);
    graph.Set(sky, "sunDirection", glm::vec3{0.f, 0.f, 3.f});
    graph.Set(sky, "turbidity", 2.2f);
    const auto updated = graph.CompileWorld(root, kSize);
    CheckSample(read(updated, ray), {0.34180313f, 0.57353854f, 1.0619885f}, 0.018f, "Edited sky");
    CheckSample(read(first, ray), original, 0.f, "Retained sky");
    try {
        graph.Set(sky, "sunDirection", glm::vec3{0.f});
        throw std::runtime_error("Accepted a zero-length sun direction");
    } catch (const std::invalid_argument&) {
        if (graph.CompileWorld(root, kSize).background_ != updated.background_) {
            throw std::runtime_error("Rejected input invalidated the sky cache");
        }
    }
}

/**
 * @brief Exercise live Preetham parameter edits and Generated rewiring on one renderer.
 * @param backend Native real-time adapter, or automatic for Dawn or a trace device.
 * @param trace Required path tracer when no real-time driver is selected.
 * @param dawn Use the native WebGPU adapter for real-time frames.
 * @param angle Optional GLES library directory.
 * @param frames Optional file for three top-down frames in native linear precision.
 * @throws std::runtime_error On bad pixels, stale bindings or redundant pipeline work.
 */
void CheckDaylightPlayback(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& frames) {
    std::ofstream stream;
    if (!frames.empty()) {
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.open(frames, std::ios::binary);
    }
    if (dawn) {
#if defined(NXR_RENDER_HAS_DAWN)
        WebGpuRenderer renderer{1280, 720, 1};
        RenderDaylight(renderer, stream);
#else
        throw std::runtime_error("Dawn is not enabled");
#endif
    } else if (backend != Backend::AUTOMATIC) {
        RealtimeRenderer renderer{
            1280, 720, {.backend_ = backend, .angle_library_directory_ = angle}
        };
        if (renderer.GetBackend() != backend) {
            throw std::runtime_error("Daylight test selected the wrong raster adapter");
        }
        RenderDaylight(renderer, stream);
    } else {
        TraceDaylight(trace, stream);
    }
    if (stream.is_open()) {
        stream.close();
    }
}

}  // namespace XOS::Nerion::Test

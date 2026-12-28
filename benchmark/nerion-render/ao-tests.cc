/**
 * @file ao-tests.cc
 * @brief Exercise local and global occlusion, custom normals and shared outputs at real hits.
 */

#include "ao-tests.h"
#include "ao-depth-tests.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"
#include "../../common/json/nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Use two disconnected sheets in one mesh to distinguish primitive and object filtering.
 * @return Immutable draw geometry with both sheets facing the camera.
 */
std::shared_ptr<Geometry> PairedSheets() {
    /*
     * The gap is exactly half the long test radius. For a centered cosine
     * hemisphere the visible fraction is the squared ratio, one quarter.
     */
    return std::make_shared<Geometry>(
        std::vector<Vertex>{
            {{-0.875f, 0.875f, 0}},
            {{0.875f, 0.875f, 0}},
            {{-0.875f, -0.875f, 0}},
            {{0.875f, -0.875f, 0}},
            {{-0.875f, 0.875f, -0.25f}},
            {{0.875f, 0.875f, -0.25f}},
            {{-0.875f, -0.875f, -0.25f}},
            {{0.875f, -0.875f, -0.25f}}},
        std::vector<std::uint32_t>{0, 2, 1, 1, 2, 3, 4, 6, 5, 5, 6, 7});
}

/**
 * @brief Keep the last graph editable while earlier snapshots share geometry.
 */
struct OcclusionGrid {
    /**
     * @brief Four columns by three rows, viewed along negative world Z.
     */
    Scene              scene_;
    OrthographicCamera camera_{-4, 4, 3, -3};

    /**
     * @brief Last receiver, owning graph and output used for distance and color edits.
     */
    std::shared_ptr<Mesh> last_;
    ShaderGraph           graph_;
    ShaderLink            control_;

    /**
     * @brief Assemble blockers on camera-hidden and camera-visible sides of each panel.
     * @throws std::exception For unavailable geometry or shader operations.
     */
    OcclusionGrid() {
        scene_.SetHighQualityRendering(true);
        scene_.SetSsaa({.samples_ = 1});
        scene_.SetMsaaSamples(1);
        scene_.SetPostEffects({});
        scene_.SetScreenSpaceAmbientOcclusion(std::nullopt);
        scene_.SetScreenSpaceIndirectLight(std::nullopt);
        scene_.SetScreenSpaceReflections(std::nullopt);
        scene_.background_ = Color{0, 0, 0, 1};
        camera_.position_.Set(0, 0, 5);

        /*
         * Exact pixel boundaries keep the comparison independent of border
         * placement. An upright step gives the preview a real depth change.
         */
        const auto  panel = std::make_shared<PlaneGeometry>(1.75f, 1.75f);
        ShaderGraph back;
        const auto  wall = back.Emission({0.3f, 0.45f, 0.6f});
        for (unsigned i = 0; i < 12; ++i) {
            const float x        = 2.f * (i % 4) - 3.f;
            const float y        = 2.f - 2.f * (i / 4);
            const auto  material = Material(i);
            last_ = scene_.CreateChild<Mesh>(i == 6 ? PairedSheets() : panel, material);
            last_->position_.Set(x, y, 0);
            if (i == 4) {
                const auto step = std::make_shared<BoxGeometry>(0.5f, 1.75f, 0.5f);
                scene_.CreateChild<Mesh>(step, wall)->position_.Set(x + 0.5f, y, 0.25f);
            } else if (i != 0 && i != 6) {
                /*
                 * Only Local must ignore another object with identical material.
                 * The next cell keeps the same two sheets in a single object.
                 */
                scene_.CreateChild<Mesh>(panel, i == 5 ? material : wall)
                    ->position_.Set(x, y, -0.25f);
            }
        }
    }

    /**
     * @brief Build the selected visible closure from a single shared authoring pool.
     * @param i Row-major cell index, zero through eleven.
     * @return Material snapshot independent of later graph changes.
     * @throws std::exception For an invalid socket or unsupported program.
     */
    MeshMaterial Material(unsigned i) {
        /*
         * The last row uses both outputs, a shader weight, linked hit data,
         * and a completely replaceable graph in that order.
         */
        if (i == 10) {
            const auto hit      = graph_.Geometry();
            const auto x        = graph_.SplitXyz(hit.position_)[0];
            const auto distance = graph_.Math("MULTIPLY_ADD", x, 0.125f, 0.375f);
            const auto normal   = graph_.VectorMath("MULTIPLY", hit.normal_, glm::vec3{-2.f});
            const auto ao       = graph_.AmbientOcclusion(distance, 1.f, normal);
            return graph_.Emission(ao.ao_);
        }
        if (i == 11) {
            const auto ao =
                graph_.AmbientOcclusion(0.5f, Color{0.8f, 0.6f, 0.4f}, std::nullopt, 16, true);
            control_ = ao.color_;
            return graph_.Emission(ao.color_);
        }
        /*
         * The short radii cannot reach the second sheet. Only Local has
         * opposite results for the split and joined geometry in cells 5 and 6.
         */
        const float                radius = i == 1 ? 0.f : i == 2 ? 0.2f : 0.5f;
        const bool                 inside = i != 4 && i != 7;
        std::optional<ShaderInput> normal;
        if (i == 7) {
            normal.emplace(glm::vec3{0, 0, -3});
        }
        const auto ao = graph_.AmbientOcclusion(
            radius, Color{0.8f, 0.6f, 0.4f}, normal, 16, inside, i == 5 || i == 6);
        if (i == 8) {
            const auto rgb = graph_.SplitRgb(ao.color_);
            return graph_.Emission(graph_.Rgb(rgb[0], ao.ao_, rgb[2]));
        }
        if (i == 9) {
            const auto blue = graph_.EmissionNode({0, 0, 1});
            const auto red  = graph_.EmissionNode({1, 0, 0});
            return graph_.Compile(graph_.MixShader(blue, red, ao.ao_));
        }
        return graph_.Emission(ao.ao_);
    }

    /**
     * @brief Publish a replacement pool or edit the retained graph on the last panel.
     * @param amount Scale of both the radius and red channel, in the unit interval.
     * @param replace Recreate equivalent links in a temporary graph.
     * @throws std::exception If a parameter edit or publication fails.
     */
    void Edit(float amount, bool replace) {
        const Color tint{0.8f * amount, 0.6f, 0.4f};
        if (replace) {
            ShaderGraph fresh;
            const auto  ao = fresh.AmbientOcclusion(0.5f * amount, tint, std::nullopt, 16, true);
            last_->SetMaterial(fresh.Emission(ao.color_));
            return;
        }
        graph_.Set(control_, "color", tint);
        graph_.Set(control_, "distance", 0.5f * amount);
        last_->SetMaterial(graph_.Compile());
    }
};

/**
 * @brief Render one linear path frame without allowing a fallback, denoiser or missing samples.
 * @param grid Frozen geometry and current material snapshots.
 * @param tracer Explicitly selected tracing device with a four-to-three image aspect ratio.
 * @param reused Require acceleration reuse on every frame after the first.
 * @return Complete image and measured device information.
 * @throws std::runtime_error If any path or device invariant is violated.
 */
TraceResult Trace(const OcclusionGrid& grid, Renderer& tracer, bool reused) {
    auto        frame   = tracer.Render(grid.scene_, grid.camera_);
    const auto& options = tracer.options_;
    const auto  count   = std::size_t(options.size_.width_) * options.size_.height_;
    if (!frame || !frame.device_ || frame.backend_ != options.backend_ || frame.denoised_ ||
        frame.acceleration_reused_ != reused ||
        frame.gpu_integration_ != (options.backend_ != TraceBackend::CPU) ||
        frame.sampling_.paths_ != count * options.samples_per_pixel_ ||
        frame.linear_pixels_.size() != count) {
        throw std::runtime_error(
            "Invalid AO path device, sampling or acceleration reuse " + frame.error_);
    }
    return frame;
}

/**
 * @brief Measure the same complete scene and sample budget as the Blender comparison.
 * @param grid Unchanged camera, geometry and graphs.
 * @param tracer Tracer with a warmed device and acceleration structure.
 * @param first Initial frame, excluded from the measured median.
 * @param directory Capture directory also containing the scene packet.
 * @throws std::exception If a measured frame falls back or a record cannot be written.
 */
void TimeOcclusion(
    const OcclusionGrid&         grid,
    Renderer&                    tracer,
    const TraceResult&           first,
    const std::filesystem::path& directory) {
    using Clock = std::chrono::steady_clock;
    std::array<double, 5> times{};
    for (auto& elapsed : times) {
        const auto start = Clock::now();
        const auto frame = Trace(grid, tracer, true);
        elapsed          = std::chrono::duration<double>(Clock::now() - start).count();
    }
    /*
     * Preserve trial order and raw values for comparison with the persistent
     * Cycles session. Timing excludes file I/O and scene reconstruction.
     */
    auto sorted = times;
    std::ranges::sort(sorted);
    const auto save = [&](const char* filename, const nlohmann::json& value) {
        std::ofstream log;
        log.exceptions(std::ios::failbit | std::ios::badbit);
        log.open(directory / filename);
        log << value;
        log.close();
    };
    save("native.txt", sorted[2]);
    save(
        "native-trials.json",
        {
            {        "trials",                  times},
            {        "median",              sorted[2]},
            {         "paths", first.sampling_.paths_},
            {        "device",   first.device_->name_},
            {"gpuIntegration", first.gpu_integration_}
    });
}

/**
 * @brief Compare a four-pixel center probe against the analytic radiance of its blocker.
 * @param frame Linear 32 by 24 path image.
 * @param index Row-major tile.
 * @param target Expected mean color.
 * @param tolerance Absolute per-channel tolerance accounting for stochastic visibility.
 * @throws std::runtime_error For a nonfinite or divergent center probe.
 */
void Expect(const TraceResult& frame, unsigned index, glm::vec3 target, float tolerance) {
    /*
     * The two central pixel centers on each axis are at +/- 0.125. Their
     * camera jitter cannot move the integration disk outside either sheet.
     */
    glm::vec3  mean{};
    const auto start = (8 * (index / 4) + 3) * 32 + (index % 4) * 8 + 3;
    for (const auto delta : {0, 1, 32, 33}) {
        const auto& p = frame.linear_pixels_.at(start + delta);
        mean += 0.25f * glm::vec3{p.r_, p.g_, p.b_};
    }
    for (unsigned c = 0; c < 3; ++c) {
        if (!std::isfinite(mean[c]) || std::abs(mean[c] - target[c]) > tolerance) {
            throw std::runtime_error(
                "AO tile " + std::to_string(index) + " expected " + std::to_string(target[c]) +
                " measured " + std::to_string(mean[c]));
        }
    }
}

/**
 * @brief Measure graph publication and synchronous offscreen renders without readbacks.
 * @param grid Editable scene and camera.
 * @param renderer Warmable native raster device.
 * @param directory Private destination for timings and the initial linear image.
 * @param output Open binary stream for linear RGBA8.
 * @throws std::exception For stale edits, an unexpected pipeline or a file failure.
 */
void Playback(
    OcclusionGrid&               grid,
    auto&                        renderer,
    const std::filesystem::path& directory,
    std::ofstream&               output) {
    renderer.UseLinearOutput();
    const auto initial = renderer.RenderToImage(grid.scene_, grid.camera_);
    const auto builds  = renderer.ForwardPipelineBuildCount();
    grid.Edit(0, true);
    const auto dark  = renderer.RenderToImage(grid.scene_, grid.camera_);
    const int  width = initial.size_.width_;
    const int  tile  = width / 4;
    const auto red   = 4 * ((5 * tile / 2) * width + 7 * tile / 2);
    if (initial.size_ != dark.size_ || initial.size_.height_ != tile * 3 ||
        initial.pixels_.size() != std::size_t(width * tile * 12) || !initial.pixels_.at(red) ||
        dark.pixels_.at(red) != 0) {
        throw std::runtime_error("AO output did not respond to a replaced graph");
    }
    /*
     * Green is never edited. At the silhouette it must brighten when the
     * radius becomes zero. Checking the tint alone would accept constant AO.
     */
    int       gain   = 0;
    const int edge   = 3 * tile + tile / 16;
    const int center = 5 * tile / 2;
    for (int y = center - 20; y < center + 20; ++y) {
        for (int x = edge + 4; x < edge + 24; ++x) {
            const auto green = 4 * (y * width + x) + 1;
            gain += int(dark.pixels_.at(green)) - int(initial.pixels_.at(green));
        }
    }
    if (gain < 40 * 20 * 10) {
        throw std::runtime_error("AO silhouette did not respond to the depth search radius");
    }
    /*
     * Even frames replace the node pool. Odd frames update the old pool.
     * Restore the original radius and tint on the final parameter edit.
     */
    using Clock = std::chrono::steady_clock;
    std::array<double, 60> times{};
    for (unsigned i = 0; i < times.size(); ++i) {
        const auto start = Clock::now();
        grid.Edit(float(i + 1) / float(times.size()), i % 2 == 0);
        renderer.RenderOffscreenAndWait(grid.scene_, grid.camera_);
        times[i] = std::chrono::duration<double>(Clock::now() - start).count();
    }
    const auto restored = renderer.RenderToImage(grid.scene_, grid.camera_);
    if (restored.pixels_ != initial.pixels_ || renderer.ForwardPipelineBuildCount() != builds) {
        throw std::runtime_error("AO replay changed the image or rebuilt a pipeline");
    }
    output.write(
        reinterpret_cast<const char*>(initial.pixels_.data()),
        static_cast<std::streamsize>(initial.pixels_.size()));
    std::ofstream log;
    log.exceptions(std::ios::failbit | std::ios::badbit);
    log.open(directory / "edits.json");
    log << nlohmann::json{
        {      "frames",  times},
        {  "initialPso", builds},
        {"replacements",     30},
        {    "rebuilds",      0}
    };
    log.close();
}

}

/**
 * @brief Check the projected solid angle, object filter and graph replacement directly.
 * @param trace Selected path integration device.
 * @throws std::exception For wrong energy, a fallback or stale geometry or tint.
 */
void CheckAmbientOcclusion(TraceBackend trace) {
    CheckVisibilityDepth();
    OcclusionGrid grid;
    Renderer      tracer;
    tracer.options_.backend_ = trace;
    tracer.SetSize(32, 24);
    tracer.SetSampling(64, 0);
    const auto frame = Trace(grid, tracer, false);

    /*
     * No blocker, short radius and ignored external object must stay
     * completely bright. A literal zero inherits the world's ten-unit radius.
     */
    for (const auto i : {0u, 2u, 5u}) {
        Expect(frame, i, glm::vec3{1}, 1.e-5f);
    }
    Expect(frame, 1, glm::vec3{0.05f}, 0.03f);
    Expect(frame, 4, glm::vec3{0.8f}, 0.15f);
    for (const auto i : {3u, 6u, 7u, 10u}) {
        Expect(frame, i, glm::vec3{0.25f}, 0.05f);
    }
    Expect(frame, 8, {0.2f, 0.25f, 0.1f}, 0.05f);
    Expect(frame, 9, {0.25f, 0, 0.75f}, 0.05f);
    Expect(frame, 11, {0.2f, 0.15f, 0.1f}, 0.05f);

    /*
     * Test in-place edits and pool replacement independently. A change
     * to the radius alone must affect the two unchanged color channels.
     */
    grid.Edit(0.25f, false);
    Expect(Trace(grid, tracer, true), 11, {0.2f, 0.6f, 0.4f}, 1.e-5f);
    grid.Edit(1, true);
    Expect(Trace(grid, tracer, true), 11, {0.2f, 0.15f, 0.1f}, 0.05f);
    /*
     * Rebind the same immutable graph at a new global distance. A linked zero
     * is an empty interval even when the scene distance reaches the next sheet.
     */
    grid.scene_.ambient_occlusion_distance_ = 0.5f;
    ShaderGraph linked;
    const auto  zero = linked.Math("MULTIPLY", linked.Geometry().backfacing_, 0.f);
    const auto  ao   = linked.AmbientOcclusion(zero, 1.f, std::nullopt, 16, true);
    grid.last_->SetMaterial(linked.Emission(ao.ao_));
    const auto updated = Trace(grid, tracer, true);
    Expect(updated, 1, glm::vec3{0.25f}, 0.05f);
    Expect(updated, 11, glm::vec3{1.f}, 1.e-5f);

    /*
     * Two placements share one object, one material and one geometry. Only
     * Local must still reject the second placement. With the filter removed,
     * the same very close sheet must survive the ray-origin rejection.
     */
    OcclusionGrid instanced;
    ShaderGraph   probes;
    const auto    local    = probes.AmbientOcclusion(0.5f, 1.f, std::nullopt, 1, true, true);
    const auto    global   = probes.AmbientOcclusion(0.5f, 1.f, std::nullopt, 128, true);
    const auto    negative = probes.AmbientOcclusion(-1.f, 1.f, std::nullopt, 16, true);
    const auto    panel    = instanced.scene_.CreateChild<InstancedMesh>(
        std::make_shared<PlaneGeometry>(8, 6),
        probes.Emission(probes.Rgb(local.ao_, global.ao_, negative.ao_)),
        2);
    panel->position_.Set(0, 0, 2);
    auto behind = panel->GetMatrixAt(1);
    behind[14]  = -1.f / 4096.f;
    panel->SetMatrixAt(1, behind);
    tracer.SetSampling(8, 0);
    Expect(Trace(instanced, tracer, false), 5, {1, 0, 1}, 0.005f);
    for (const unsigned count : {0u, 129u}) {
        try {
            (void)probes.AmbientOcclusion(1.f, 1.f, std::nullopt, count);
        } catch (const std::invalid_argument&) {
            continue;
        }
        throw std::runtime_error("Invalid AO sample count accepted");
    }
}

/**
 * @brief Capture a complete native frame and the exact corresponding Blender inputs.
 * @param backend Raster backend or automatic for path tracing and Dawn.
 * @param trace Path backend required for non-raster captures.
 * @param dawn Select native WebGPU preview.
 * @param angle Optional GLES library directory.
 * @param directory Isolated output directory.
 * @param samples Positive to benchmark the given SPP, zero for the standard audit.
 * @param preview Use the lower 960 by 720 resolution for a separate raster audit.
 * @throws std::exception For failed backend selection, capture or file operations.
 */
void WriteOcclusionGrid(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory,
    unsigned                     samples,
    bool                         preview) {
    std::filesystem::create_directories(directory);
    const bool live = dawn || backend != Backend::AUTOMATIC;
    if (live && samples) {
        throw std::invalid_argument("AO path timing requires a tracing backend");
    }
    if (preview && !live) {
        throw std::invalid_argument("AO preview requires a forward backend");
    }
    OcclusionGrid grid;
    Renderer      tracer;
    tracer.options_.backend_ = trace;
    const int tile           = preview ? 240 : live ? 320 : samples ? 128 : 32;
    tracer.SetSize(4 * tile, 3 * tile);
    tracer.SetSampling(samples ? samples : 32, 0);
    auto snapshot = Detail::CaptureTraceScene(grid.scene_, grid.camera_, tracer.options_);
    Detail::PrepareTraceGeometry(snapshot, {});
    Detail::WritePacket(directory, snapshot, tracer.options_, nullptr, 1.f, &grid.scene_);
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(directory / "native.bin", std::ios::binary);
    if (dawn) {
#if defined(NXR_RENDER_HAS_DAWN)
        WebGpuRenderer renderer{4 * tile, 3 * tile, 1};
        Playback(grid, renderer, directory, output);
#else
        throw std::runtime_error("Native WebGPU disabled");
#endif
    } else if (live) {
        RealtimeRenderer renderer{
            4 * tile, 3 * tile, {.backend_ = backend, .angle_library_directory_ = angle}
        };
        if (renderer.GetBackend() != backend) {
            throw std::runtime_error("Incorrect AO preview device");
        }
        Playback(grid, renderer, directory, output);
    } else {
        const auto frame = Trace(grid, tracer, false);
        if (samples) {
            TimeOcclusion(grid, tracer, frame, directory);
        }
        static_assert(sizeof(Color) == 4 * sizeof(float));
        output.write(
            reinterpret_cast<const char*>(frame.linear_pixels_.data()),
            static_cast<std::streamsize>(frame.linear_pixels_.size() * sizeof(Color)));
    }
    output.close();
}

}

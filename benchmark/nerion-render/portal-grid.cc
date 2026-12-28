/**
 * @file portal-grid.cc
 * @brief Check signed destinations, conditional branches and forward transparency.
 */

#include "portal-grid.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"
#include "../../common/json/nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Set the same linear output and coverage controls for both raster fixtures.
 * @param scene Empty scene that will receive emissive and transparent planes.
 */
void ConfigurePreview(Scene& scene) {
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    scene.SetMsaaSamples(1);
    scene.SetPostEffects({});
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    scene.background_ = Color{0, 0, 0, 1};
}

/**
 * @brief Create twelve independent snapshots in front of four emissive strips.
 * @details Rays reaching a different column see an identifiable color. All
 * portals precede the opaque strips in insertion order to test depth sorting.
 */
struct PortalGrid {
    /**
     * @brief Dark world and orthographic camera looking down the negative Z axis.
     */
    Scene              scene_;
    OrthographicCamera camera_{-4, 4, 2.25f, -2.25f};

    /**
     * @brief Editable graph, shared tint and last mesh for the runtime tests.
     */
    ShaderGraph           graph_;
    ShaderLink            tint_{graph_.Rgb(0.65f, 0.55f, 0.3f)};
    std::shared_ptr<Mesh> last_;

    /**
     * @brief Freeze the portals, then put a distinct opaque strip behind each column.
     * @param interior Move the two aim points off the shared diagonals of the same strips.
     * @throws std::exception For unsupported graph operations or missing geometry.
     */
    explicit PortalGrid(bool interior) {
        ConfigurePreview(scene_);
        camera_.position_.Set(0, 0, 5);

        /*
         * Keep a two-pixel border at 160 by 90. Exact pixel boundaries
         * isolate coverage filtering from the interior color comparison.
         */
        const auto plane = std::make_shared<PlaneGeometry>(1.8f, 1.3f);
        for (unsigned index = 0; index < 12; ++index) {
            last_ = scene_.CreateChild<Mesh>(plane, Material(index, interior ? 0.25f : 0.f));
            last_->position_.Set(2.f * (index % 4) - 3.f, 1.5f * (1.f - index / 4), 1.f);
        }

        /*
         * Retain the last portal as the active graph while publishing
         * emissive strips through a separate authoring pool.
         */
        ShaderGraph                background;
        const auto                 strip = std::make_shared<PlaneGeometry>(2.f, 4.5f);
        const std::array<Color, 4> palette{
            Color{0.78f, 0.11f, 0.08f},
            Color{0.05f, 0.72f, 0.19f},
            Color{0.06f, 0.23f, 0.84f},
            Color{0.85f,  0.6f, 0.09f}
        };
        for (unsigned i = 0; i < palette.size(); ++i) {
            const auto wall = scene_.CreateChild<Mesh>(strip, background.Emission(palette[i]));
            wall->position_.Set(2.f * i - 3.f, 0, -1);
        }
    }

    /**
     * @brief Publish a standalone, spatially varying or mixed ray portal.
     * @param index Row-major position, zero through eleven.
     * @param offset Horizontal shift of the two aim points in world space.
     * @return Stable snapshot, independent of later graph mutations.
     * @throws std::exception For invalid expressions or destinations.
     */
    MeshMaterial Material(unsigned index, float offset) {
        using V          = glm::vec3;
        const auto point = graph_.Geometry().position_;
        switch (index) {
        case 0: return graph_.RayPortal();
        case 1: return graph_.RayPortal(Color{1, 0, 0}, V{3, 1.5f, 0});
        case 2: return graph_.RayPortal(Color{0, 1, 0}, std::nullopt, V{-2, 0, -2});
        case 3: return graph_.RayPortal(Color{0, 0, 1}, V{}, V{1, 0, -1});
        case 4: return graph_.RayPortal(tint_, graph_.VectorMath("ADD", point, V{2, 0, -0.5f}));
        case 5:
            return graph_.RayPortal(
                tint_, std::nullopt, graph_.VectorMath("SUBTRACT", V{3 + offset, 0, -1}, point));
        case 6: {
            /*
             * One spatial producer feeds the tint as well as both vectors.
             * Signed subtraction has to survive every SVM register write.
             */
            const auto modulation = graph_.VectorMath("MULTIPLY", point, V{0.28f, 0.3f, 0.1f});
            const auto color      = graph_.VectorMath("ADD", modulation, V{0.16f, 0.5f, 0.6f});
            const auto target     = graph_.VectorMath("ADD", point, V{-2, 0, -0.5f});
            return graph_.RayPortal(
                color, target, graph_.VectorMath("SUBTRACT", V{-3 + offset, 0, -1}, target));
        }
        case 7:
            return graph_.RayPortal(
                0.75f, V{-1, 0, 0}, graph_.VectorMath("SUBTRACT", V{1, 0, 0}, point));
        case 8: {
            const auto portal = graph_.RayPortalNode(tint_, V{1, 0, 0});
            const auto light  = graph_.EmissionNode(Color{0.08f, 0.15f, 0.27f});
            return graph_.Compile(graph_.MixShader(light, portal, 0.625f));
        }
        case 9: {
            const auto portal = graph_.RayPortalNode(0.35f, V{3, 0, 0});
            const auto light  = graph_.EmissionNode(Color{0.22f, 0.12f, 0.15f});
            return graph_.Compile(graph_.AddShader(light, portal));
        }
        case 10: {
            const auto a = graph_.RayPortalNode(0.5f, V{-3, 0, 0});
            const auto b = graph_.RayPortalNode(0.5f, V{-1, 0, 0});
            return graph_.Compile(graph_.MixShader(a, b, 0.25f));
        }
        default: return Pair(graph_, tint_);
        }
    }

    /**
     * @brief Construct two portals sharing one input in the specified node pool.
     * @param graph Authoring graph for this version.
     * @param tint Shared producer belonging to that graph.
     * @return Immutable snapshot independent of the lifetime of the pool.
     * @throws std::exception For an invalid link or publication failure.
     */
    static MeshMaterial Pair(ShaderGraph& graph, ShaderLink tint) {
        const auto a = graph.RayPortalNode(tint, glm::vec3{-3, 0, 0});
        const auto b = graph.RayPortalNode(tint, glm::vec3{1, 0, 0});
        return graph.Compile(graph.AddShader(a, b));
    }

    /**
     * @brief Update the shared producer of two independently selected portal leaves.
     * @param scale Fraction of the original transmission.
     * @param replace Recreate the same topology in an independent short-lived pool.
     * @throws std::exception For a failed publication or stale link.
     */
    void Edit(float scale, bool replace = false) {
        if (replace) {
            ShaderGraph fresh;
            last_->SetMaterial(Pair(fresh, fresh.Rgb(0.65f * scale, 0.55f * scale, 0.3f * scale)));
            return;
        }
        graph_.Set(tint_, "red", 0.65f * scale);
        graph_.Set(tint_, "green", 0.55f * scale);
        graph_.Set(tint_, "blue", 0.3f * scale);
        last_->SetMaterial(graph_.Compile());
    }
};

/**
 * @brief Save a checked JSON record or scalar measurement.
 * @param path Destination in this test's temporary directory.
 * @param value Complete serializable measurement.
 * @throws std::exception For encoding or file errors.
 */
void Save(const std::filesystem::path& path, const nlohmann::json& value) {
    std::ofstream file;
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.open(path);
    file << value;
    file.close();
}

/**
 * @brief Verify coverage and depth ordering for overlapping transparent materials.
 * @param renderer Warm native forward renderer with linear output.
 * @param camera Orthographic eye used by the main grid.
 * @param directory Output folder for the independent reference scene.
 * @throws std::exception For incorrect compositing or unstable pipeline reuse.
 */
void CheckOverlay(auto& renderer, const Camera& camera, const std::filesystem::path& directory) {
    Scene scene;
    ConfigurePreview(scene);
    ShaderGraph graph;

    /*
     * Submit the same layers in the same order in columns one and two.
     * Only their depths change. A black portal must obscure just the layers
     * behind it, including when the nearer half-red plane was recorded first.
     */
    const auto plane = std::make_shared<PlaneGeometry>(1.8f, 3.f);
    const auto add   = [&](float x, float z, const MeshMaterial& material) {
        scene.CreateChild<Mesh>(plane, material)->position_.Set(x, 0, z);
    };
    const auto clear = graph.TransparentNode();
    const auto red   = graph.EmissionNode({1, 0, 0});
    const auto half  = graph.Compile(graph.MixShader(clear, red, 0.5f));
    const auto dark  = graph.RayPortal(0.f);
    add(-3, 2, half);
    add(-3, 1, dark);
    add(-1, 1, half);
    add(-1, 2, dark);

    /*
     * Half surface coverage and half transmission leave three quarters
     * of the blue backdrop. Additive light receives only the coverage.
     */
    const auto window = graph.RayPortalNode(0.5f);
    const auto glow   = graph.EmissionNode({0, 0.25f, 0});
    add(1, 1, graph.Compile(graph.MixShader(clear, window, 0.5f)));
    add(3, 1, graph.Compile(graph.MixShader(clear, graph.AddShader(glow, window), 0.5f)));
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(8, 4.5f), graph.Emission({0, 0, 1}))
        ->position_.Set(0, 0, -1);

    /*
     * Check RGB and coverage in the middle of each panel before the
     * reference run. Replaying the exact scene must need no extra PSO.
     */
    const auto                         frame  = renderer.RenderToImage(scene, camera);
    const auto                         builds = renderer.ForwardPipelineBuildCount();
    constexpr std::array<glm::vec4, 4> kTargets{
        glm::vec4{0.5f,      0,     0, 1},
        glm::vec4{   0,      0,     0, 1},
        glm::vec4{   0,      0, 0.75f, 1},
        glm::vec4{   0, 0.125f, 0.75f, 1}
    };
    for (unsigned column = 0; column < kTargets.size(); ++column) {
        const auto pixel = 4 * (360 * 1280 + column * 320 + 160);
        for (unsigned channel = 0; channel < 4; ++channel) {
            const float actual = frame.pixels_.at(pixel + channel) / 255.f;
            if (std::abs(actual - kTargets[column][channel]) > 1.00001f / 255.f) {
                throw std::runtime_error(
                    "Portal overlay column " + std::to_string(column) + " channel " +
                    std::to_string(channel) + " got " + std::to_string(actual));
            }
        }
    }
    if (renderer.RenderToImage(scene, camera).pixels_ != frame.pixels_ ||
        renderer.ForwardPipelineBuildCount() != builds) {
        throw std::runtime_error("Portal overlay replay changed pixels or pipeline count");
    }

    /*
     * The independent EEVEE reference reconstructs actual graph wiring
     * and transforms, including the submission order of transparent draws.
     */
    Renderer packet;
    packet.SetSize(1280, 720);
    packet.SetSampling(128, 0);
    auto snapshot = Detail::CaptureTraceScene(scene, camera, packet.options_);
    Detail::PrepareTraceGeometry(snapshot, {});
    std::filesystem::create_directories(directory);
    Detail::WritePacket(directory, snapshot, packet.options_, nullptr, 1.f, &scene);
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(directory / "native.bin", std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(frame.pixels_.data()),
        static_cast<std::streamsize>(frame.pixels_.size()));
    output.close();
}

/**
 * @brief Measure synchronous 720p portal edits and reject stale images or additional PSOs.
 * @param grid Camera, meshes and editable graph.
 * @param renderer Actual native adapter selected by the caller.
 * @param directory Destination for frame timing metadata.
 * @param output Binary stream for scene-linear RGBA8.
 * @throws std::exception For a missing edit, extra pipeline or rendering failure.
 */
void Playback(
    PortalGrid&                  grid,
    auto&                        renderer,
    const std::filesystem::path& directory,
    std::ofstream&               output) {
    renderer.UseLinearOutput();
    const auto initial = renderer.RenderToImage(grid.scene_, grid.camera_);
    const auto builds  = renderer.ForwardPipelineBuildCount();
    grid.Edit(0, true);
    const auto     dark   = renderer.RenderToImage(grid.scene_, grid.camera_);
    constexpr auto kProbe = 4 * (600 * 1280 + 1120);
    output.write(
        reinterpret_cast<const char*>(initial.pixels_.data()),
        static_cast<std::streamsize>(initial.pixels_.size()));
    if (initial.pixels_.size() != 1280 * 720 * 4 || initial.pixels_.at(kProbe) < 180 ||
        dark.pixels_.at(kProbe) != 0) {
        throw std::runtime_error(
            "Portal transparency before and after removing tint " +
            std::to_string(initial.pixels_.at(kProbe)) + " / " +
            std::to_string(dark.pixels_.at(kProbe)));
    }

    /*
     * Time each published graph and completed frame. Readbacks and the
     * pipeline accounting checks are outside the measured interval.
     */
    using Clock = std::chrono::steady_clock;
    std::array<double, 60> times{};
    for (unsigned i = 0; i < times.size(); ++i) {
        const auto start = Clock::now();
        grid.Edit(float(i + 1) / float(times.size()), i % 2 == 0);
        renderer.RenderOffscreenAndWait(grid.scene_, grid.camera_);
        times[i] = std::chrono::duration<double>(Clock::now() - start).count();
    }
    const auto final = renderer.RenderToImage(grid.scene_, grid.camera_);
    if (initial.pixels_ != final.pixels_ || builds != renderer.ForwardPipelineBuildCount()) {
        throw std::runtime_error("Portal graph replay changed its image or rebuilt a PSO");
    }
    CheckOverlay(renderer, grid.camera_, directory / "overlay");
    Save(
        directory / "edits.json",
        {
            {      "frames",            times},
            {"replacements", times.size() / 2},
            {  "initialPso",           builds},
            {    "rebuilds",                0}
    });
}

}

/**
 * @brief Export native images and immutable scene packets for the reference renderer.
 * @param backend Explicit raster adapter, automatic for Dawn or tracing.
 * @param trace Path device, required without host fallback.
 * @param dawn Select native WebGPU rasterization.
 * @param angle Optional library location for GLES.
 * @param directory Private capture directory.
 * @param samples Timed 640 by 360 sample count or zero for the small audit.
 * @param interior Aim the two converging ray bundles inside the triangles for a paired control.
 * @throws std::exception For inconsistent execution statistics or failed edits.
 */
void WritePortalGrid(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory,
    unsigned                     samples,
    bool                         interior) {
    std::filesystem::create_directories(directory);
    const bool     live  = dawn || backend != Backend::AUTOMATIC;
    const unsigned scale = live ? 8 : samples ? 4 : 1;
    const unsigned spp   = samples ? samples : 128;
    PortalGrid     grid{interior};
    Renderer       tracer;
    tracer.options_.backend_ = trace;
    tracer.SetSize(160 * scale, 90 * scale);
    tracer.SetSampling(spp, samples ? 1 : 0);
    auto snapshot = Detail::CaptureTraceScene(grid.scene_, grid.camera_, tracer.options_);
    Detail::PrepareTraceGeometry(snapshot, {});
    Detail::WritePacket(directory, snapshot, tracer.options_, nullptr, 1.f, &grid.scene_);
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(directory / "native.bin", std::ios::binary);
    if (dawn) {
#if defined(NXR_RENDER_HAS_DAWN)
        WebGpuRenderer renderer{1280, 720, 1};
        Playback(grid, renderer, directory, output);
#else
        throw std::runtime_error("Native WebGPU disabled");
#endif
    } else if (live) {
        RealtimeRenderer renderer{
            1280, 720, {.backend_ = backend, .angle_library_directory_ = angle}
        };
        if (renderer.GetBackend() != backend) {
            throw std::runtime_error("Wrong portal adapter");
        }
        Playback(grid, renderer, directory, output);
    } else {
        /*
         * Every measured render retains the initial acceleration structure.
         * Edited materials must not invalidate the geometry.
         */
        const auto capture = [&](bool reused) {
            auto frame = tracer.Render(grid.scene_, grid.camera_);
            if (!frame || !frame.device_ || frame.backend_ != trace || frame.denoised_ ||
                frame.acceleration_reused_ != reused ||
                frame.gpu_integration_ != (trace != TraceBackend::CPU) ||
                frame.sampling_.paths_ != std::uint64_t(160 * 90) * scale * scale * spp ||
                frame.linear_pixels_.size() != 160 * 90 * scale * scale) {
                throw std::runtime_error("Invalid portal path device or reuse " + frame.error_);
            }
            return frame;
        };
        using Clock                   = std::chrono::steady_clock;
        const auto            begin   = Clock::now();
        const auto            initial = capture(false);
        const auto            warm    = std::chrono::duration<double>(Clock::now() - begin).count();
        std::array<double, 5> times{};
        for (auto& t : times) {
            const auto start = Clock::now();
            const auto frame = capture(true);
            t                = std::chrono::duration<double>(Clock::now() - start).count();
        }
        auto sorted = times;
        std::ranges::sort(sorted);
        Save(directory / "native.txt", sorted[2]);
        Save(
            directory / "native-trials.json",
            {
                {        "trials",                    times},
                {        "median",                sorted[2]},
                {         "paths", initial.sampling_.paths_},
                {        "warmup",                     warm},
                {        "device",   initial.device_->name_},
                {"gpuIntegration", initial.gpu_integration_}
        });
        static_assert(sizeof(Color) == 4 * sizeof(float));
        output.write(
            reinterpret_cast<const char*>(initial.linear_pixels_.data()),
            static_cast<std::streamsize>(initial.linear_pixels_.size() * sizeof(Color)));
        if (!samples) {
            grid.Edit(0, true);
            const auto dark = capture(true);
            grid.Edit(1);
            const auto         restored = capture(true);
            constexpr unsigned kProbe   = 75 * 160 + 140;
            if (initial.linear_pixels_[kProbe].r_ < 0.2f || dark.linear_pixels_[kProbe].r_ != 0 ||
                restored.linear_pixels_[kProbe].r_ != initial.linear_pixels_[kProbe].r_) {
                throw std::runtime_error("Stale portal graph on retained trace geometry");
            }
        }
    }
    output.close();
}

}

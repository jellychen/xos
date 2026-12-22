/**
 * @file webgpu.cc
 * @brief Submit one WebGPU material frame on the browser event loop.
 */

#include "forward-ggx.h"
#include "playback-material.h"
#include "webgpu-shadows.h"

#include <emscripten/emscripten.h>

#include <array>
#include <cmath>
#include <cstdio>

namespace XOS::Nerion::Test {

/**
 * @brief Draw a nested surface, edit its gain and reconnect a live position socket.
 * @param canvas Existing 32 by 32 renderer with a warmed forward pipeline.
 * @throws std::exception If graph compilation or a GPU submission fails.
 */
void CheckForwardMix(RealtimeRenderer& canvas) {
    /*
     * The native benchmark uses the same frame, unit directional color and node pool.
     * Keep the linear bytes so the test harness can compare the whole canvas directly.
     */
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    scene.SetMsaaSamples(1);
    scene.SetPostEffects({});
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 1.5f)->position_.Set(0.5f, 0.35f, 1);
    OrthographicCamera camera{-16.f / 9, 16.f / 9, 1, -1};
    camera.position_.Set(0, 0, 3);
    PlaybackMaterial material;
    auto&            graph = material.graph_;
    const auto       mesh  = scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(4, 2.5f), graph.Compile(material.root_));
    canvas.UseLinearOutput();
    canvas.SetSize(1280, 720);
    EM_ASM({ Module.mixPipeline = Module.nxrCanvases.states.values().next().value.pipeline; });

    /*
     * Compare two complete rank periods on opposite edges. Reuse the original
     * pipeline through both a change in graph structure and scalar-only edits.
     */
    for (int spatial = 0; spatial < 2; ++spatial) {
        if (spatial) {
            material.ConnectSpatial();
        }
        for (int frame : {0, 30, 60}) {
            graph.Set(material.gain_, "b", 0.1f + 0.8f * frame / 60);
            mesh->SetMaterial(graph.Compile(material.root_));
            if (canvas.Render(scene, camera) != FrameStatus::RENDERED ||
                !EM_ASM_INT(
                    {
                        const state = Module.nxrCanvases.states.values().next().value;
                        if (state.pipeline != Module.mixPipeline) {
                            return 0;
                        }
                        const image  = document.createElement("canvas");
                        image.width  = 1280;
                        image.height = 720;
                        const read   = image.getContext("2d");
                        read.drawImage(state.canvas, 0, 0);
                        const data = read.getImageData(0, 0, 1280, 720).data;
                        if (Module.onMixFrame) {
                            Module.onMixFrame($0, $1, data);
                        }
                        function edge(x) {
                            let sum = 0;
                            for (let row = 0; row < 64; ++row) {
                                for (let col = 0; col < 64; ++col) {
                                    sum += data[4 * (1280 * row + x + col)];
                                }
                            }
                            return sum / 4096;
                        }
                        const left  = edge(0);
                        const right = edge(1216);
                        if ($1 == 30 && ($0 ? left - right <= 4 : left != right)) {
                            return 0;
                        }
                        if ($1 == 0) {
                            Module.mixRed = left;
                        }
                        return $1 != 60 || left + 12 < Module.mixRed;
                    },
                    spatial,
                    frame)) {
                std::fprintf(
                    stderr,
                    "WebGPU nested graph or pipeline reuse failed at %d/%d\n",
                    spatial,
                    frame);
                emscripten_force_exit(1);
            }
        }
    }
    EM_ASM({
        delete Module.mixPipeline;
        delete Module.mixRed;
    });
    canvas.SetSize(32, 32);
    canvas.UseDisplayOutput();
    std::printf("Verified WebGPU nested mix, live spatial edits and pipeline reuse\n");
}

/**
 * @brief Verify forward closure energy and canvas pipeline reuse in sRGB.
 * @param canvas Existing 32 by 32 drawing surface.
 */
void CheckForwardGgx(RealtimeRenderer& canvas) {
    /*
     * Canvas presentation uses sRGB. Recover linear bytes before checking
     * each band against the same references as the native framebuffer.
     */
    ProbeForwardGgx(
        [&](const Scene& scene, const Camera& camera, const auto& expected, bool multi) {
            if (canvas.Render(scene, camera) != FrameStatus::RENDERED ||
                !EM_ASM_INT(
                    {
                        const state = Module.nxrCanvases.states.values().next().value;
                        if ($1) {
                            Module.opticalProbe = Array.of(state.pipeline, state.optical);
                        } else {
                            const prior = Module.opticalProbe;
                            delete Module.opticalProbe;
                            if (prior[0] != state.pipeline || prior[1] != state.optical) {
                                return 0;
                            }
                        }
                        const copy = document.createElement("canvas");
                        copy.width = copy.height = 32;
                        const read               = copy.getContext("2d");
                        read.drawImage(state.canvas, 0, 0);
                        const rgb = read.getImageData(0, 16, 32, 1).data;
                        for (let i = 0; i < 12; ++i) {
                            const v = rgb[4 * (4 + 8 * Math.floor(i / 3)) + i % 3] / 255;
                            const linear =
                                v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4);
                            if (Math.abs(Math.round(255 * linear) - HEAPU8[$0 + i]) > 1) {
                                return 0;
                            }
                        }
                        return 1;
                    },
                    expected.data(),
                    int(multi))) {
                std::fprintf(stderr, "WebGPU forward closure or pipeline reuse failed\n");
                emscripten_force_exit(1);
            }
        });
    std::printf("Verified WebGPU forward GGX and pipeline reuse\n");
}

/**
 * @brief Check all three GGX closures against direct-light samples captured from Cycles 5.1.2.
 */
void CheckGgx() {
    /*
     * Identical orthographic framing to the third point of the direct node audit.
     */
    Scene       scene;
    ShaderGraph graph;
    const Color tint{0.8f, 0.65f, 0.12f};
    const auto  plane = std::make_shared<PlaneGeometry>(1, 1);
    scene.CreateChild<Mesh>(plane, graph.Glass(tint, 0.8f))->position_.Set(-1, 0, 0);
    scene.CreateChild<Mesh>(plane, graph.Glossy(tint, 0.8f));
    scene.CreateChild<Mesh>(plane, graph.Principled(tint, 0.8f, 0.65f))->position_.Set(1, 0, 0);
    scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2)->position_.Set(0.5f, 0.35f, 1);
    OrthographicCamera camera{-1.5f, 1.5f, 0.5f, -0.5f};
    camera.position_.Set(0, 0, 4);
    Renderer renderer;
    renderer.options_.backend_ = TraceBackend::WEBGPU_COMPUTE;
    renderer.SetSize(24, 8);
    renderer.SetSampling(1, 0);
    (void)renderer.RenderAsync(
        scene, camera, {.complete_ = [](TraceResult result) {
            const std::array reference{
                Color{0.01024404f, 0.00825633f, 0.00148396f},
                Color{0.38432667f, 0.28375408f, 0.03904210f},
                Color{0.40439767f, 0.31150940f, 0.05269429f}
            };
            if (!result || !result.gpu_integration_ ||
                result.backend_ != TraceBackend::WEBGPU_COMPUTE ||
                result.linear_pixels_.size() != 192) {
                std::fprintf(stderr, "Missing WebGPU GGX frame %s\n", result.error_.c_str());
                emscripten_force_exit(1);
                return;
            }
            for (unsigned i = 0; i < 192; ++i) {
                const auto a = result.linear_pixels_[i];
                const auto b = reference[(i % 24) / 8];
                if (!(std::abs(a.r_ - b.r_) < 1.e-4f && std::abs(a.g_ - b.g_) < 1.e-4f &&
                      std::abs(a.b_ - b.b_) < 1.e-4f && std::abs(a.a_ - 1.f) < 1.e-4f)) {
                    std::fprintf(
                        stderr, "WebGPU GGX pixel %u differs (%f, %f, %f)\n", i, a.r_, a.g_, a.b_);
                    emscripten_force_exit(1);
                    return;
                }
            }
            std::printf("Verified WebGPU GGX on %s\n", result.device_->name_.c_str());
            emscripten_force_exit(0);
        }});
}

/**
 * @brief Verify the clipped ray length and HDR distance gain on WebGPU compute.
 */
void CheckFalloff() {
    ShaderGraph graph;
    const auto  power = graph.LightFalloff(0.125f, 4.f);
    Scene       scene;
    scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(3, 3),
        graph.Emission(
            {1, 0.5f, 0.25f}, graph.Math("ADD", graph.Output(power, "constant"), power)));
    OrthographicCamera camera{-1, 1, 1, -1, 0.25f, 20.f};
    camera.position_.Set(0, 0, 4.25f);
    Renderer renderer;
    renderer.options_.backend_ = TraceBackend::WEBGPU_COMPUTE;
    renderer.SetSize(8, 8);
    renderer.SetSampling(1, 0);
    (void)renderer.RenderAsync(
        scene, camera, {.complete_ = [](TraceResult result) {
            if (!result || !result.gpu_integration_ ||
                result.backend_ != TraceBackend::WEBGPU_COMPUTE ||
                result.linear_pixels_.size() != 64) {
                std::fprintf(stderr, "WebGPU falloff dispatch failed %s\n", result.error_.c_str());
                emscripten_force_exit(1);
            }
            for (const auto& pixel : result.linear_pixels_) {
                if (!(std::abs(pixel.r_ - 1.7f) < 1.e-5f && std::abs(pixel.g_ - 0.85f) < 1.e-5f &&
                      std::abs(pixel.b_ - 0.425f) < 1.e-5f)) {
                    std::fprintf(stderr, "WebGPU falloff radiance failed\n");
                    emscripten_force_exit(1);
                }
            }
            std::printf("Verified WebGPU HDR Light Falloff\n");
            CheckGgx();
        }});
}

/**
 * @brief Verify a changing four-dimensional HDR texture on WebGPU compute.
 */
void CheckNoise() {
    /*
     * Every texel must lie above unity. A UNORM conversion in any upload
     * path would therefore fail even with a different jitter sequence.
     */
    ShaderGraph graph;
    graph.SetBakeSize({21, 17});
    const auto field = graph.Noise4D(0.23f, 3.f, 0.f);
    graph.Set(field, "fractal", "HETERO_TERRAIN");
    graph.Set(field, "offset", 2.f);
    Scene scene;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(3, 3), graph.Emission(field));
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 3);
    Renderer renderer;
    renderer.options_.backend_ = TraceBackend::WEBGPU_COMPUTE;
    renderer.SetSize(8, 8);
    renderer.SetSampling(1, 0);
    (void)renderer.RenderAsync(
        scene, camera, {.complete_ = [](TraceResult result) {
            if (!result || !result.gpu_integration_ || result.linear_pixels_.size() != 64 ||
                !(result.linear_pixels_[36].r_ > 1.f && result.linear_pixels_[36].r_ < 3.f)) {
                std::fprintf(stderr, "WebGPU 4D emission failed\n");
                emscripten_force_exit(1);
            }
            std::printf("WebGPU 4D terrain emission %f\n", result.linear_pixels_[36].r_);
            CheckFalloff();
        }});
}

/**
 * @brief Exercise the packed binary16 path on the browser device.
 */
void CheckSpectrum() {
    ShaderGraph graph;
    graph.SetBakeSize({17, 13});
    const auto tint = graph.Blackbody(graph.Remap(graph.Gabor(), 1100.f, 1500.f));
    Scene      scene;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), graph.Emission(tint));
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 3);
    Renderer renderer;
    renderer.options_.backend_ = TraceBackend::WEBGPU_COMPUTE;
    renderer.SetSize(8, 8);
    renderer.SetSampling(1, 0);
    (void)renderer.RenderAsync(
        scene, camera, {.complete_ = [](TraceResult result) {
            if (!result || !result.gpu_integration_ || !(result.linear_pixels_[36].r_ > 3.f)) {
                std::fprintf(stderr, "WebGPU spectral map failed %s\n", result.error_.c_str());
                emscripten_force_exit(1);
            }
            std::printf("WebGPU thermal emission %f\n", result.linear_pixels_[36].r_);
            CheckNoise();
        }});
}

/**
 * @brief Assert real WebGPU integration, the current sample budget and the linked material.
 * @param frame Terminal result delivered after all browser readbacks.
 */
void Complete(TraceResult frame) {
    const bool valid = frame && frame.backend_ == TraceBackend::WEBGPU_COMPUTE &&
                       frame.gpu_integration_ && frame.linear_pixels_.size() == 32 * 32 &&
                       frame.sampling_.paths_ == 32 * 32 * 4 &&
                       frame.linear_pixels_[16 * 32 + 9].r_ > 0.65f &&
                       frame.linear_pixels_[16 * 32 + 22].b_ > 0.65f &&
                       frame.linear_pixels_[16 * 32 + 22].r_ < 0.4f &&
                       std::abs(frame.linear_pixels_[16 * 32 + 16].g_ - 0.04f) < 0.001f;
    if (!valid) {
        std::fprintf(stderr, "WebGPU integration failed %s\n", frame.error_.c_str());
        emscripten_force_exit(1);
    }
    std::printf("WebGPU path integration on %s\n", frame.device_->name_.c_str());

    /*
     * A second dispatch isolates the height decoder and diffuse masking term.
     */
    ShaderGraph graph;
    graph.SetBakeSize({16, 16});
    const auto ramp   = graph.Add(NodeKind::GRADIENT);
    const auto normal = graph.Bump(ShaderLink{ramp, "value"}, 0.4f);
    Scene      scene;
    scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(2, 2), graph.Diffuse(0.8f, 0.f, normal));
    const auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    light->position_.Set(0.5f, 0.35f, 1.f);
    OrthographicCamera camera{-0.5f, 0.5f, 0.5f, -0.5f};
    camera.position_.Set(0, 0, 4);
    Renderer renderer;
    renderer.options_.backend_ = TraceBackend::WEBGPU_COMPUTE;
    renderer.SetSize(8, 8);
    renderer.SetSampling(1, 0);
    (void)renderer.RenderAsync(
        scene, camera, {.complete_ = [](TraceResult result) {
            /*
             * The slope is 0.4/2. The projected slope variance is (0.2)^2 / 8.
             */
            const float masking = 2.f / (1.f + std::sqrt(1.f + 0.005f * 0.3725f));
            const float expected =
                1.6f * 0.9f * masking / (3.14159265f * std::sqrt(1.04f * 1.3725f));
            const bool validFrame = result && result.gpu_integration_ &&
                                    result.backend_ == TraceBackend::WEBGPU_COMPUTE &&
                                    result.linear_pixels_.size() == 64;
            const float value = validFrame ? result.linear_pixels_[36].r_ : -1.f;
            std::printf("WebGPU trace bump %.7f expected %.7f\n", value, expected);
            if (!(std::abs(value - expected) <= 1.e-4f)) {
                std::fprintf(stderr, "WebGPU height gradient failed %s\n", result.error_.c_str());
                emscripten_force_exit(1);
            }
            CheckSpectrum();
        }});
}

}

/**
 * @brief Exercise browser discovery and asynchronous lifetime after scene destruction.
 * @return The event loop retains control until completion.
 */
int main() {
    using namespace XOS::Nerion;
    Renderer::GetCapabilitiesAsync([](TraceCapabilities capabilities) {
        /*
         * Submit explicitly even when discovery fails so the test reports the device error.
         */
        std::printf("Found %zu backend entries\n", capabilities.backends_.size());
        Renderer renderer;
        renderer.options_.backend_ = TraceBackend::WEBGPU_COMPUTE;
        renderer.SetSize(32, 32);
        renderer.SetSampling(4, 2);
        ShaderGraph graph;
        graph.SetBakeSize({32, 32});
        const auto gradient = graph.Add(NodeKind::GRADIENT);
        const auto ramp     = graph.Add(
            NodeKind::COLOR_RAMP,
            {
                {"factor", ShaderLink{gradient, "value"}}
        });
        graph.SetRamp(
            ramp,
            std::array{
                RampStop{0, {1, 0, 0}},
                RampStop{1, {0, 0, 1}}
        });
        const auto surface = graph.Add(
            NodeKind::PRINCIPLED,
            {
                {       "baseColor",     ShaderLink{ramp, "color"}},
                {        "specular",                           0.f},
                {       "roughness", ShaderLink{gradient, "value"}},
                {"emissionStrength",                         0.25f},
                {   "emissionColor",     ShaderLink{ramp, "color"}}
        });
        Scene      scene;
        const auto mesh = scene.CreateChild<Mesh>(
            std::make_shared<PlaneGeometry>(1.8f, 1.8f), graph.Compile(surface));
        const auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 3);
        light->position_.Set(0, 0, 4);
        auto camera = MakePerspectiveCamera();
        camera.position_.Set(0, 0, 3);
        camera.LookAt(0, 0, 0);
        RealtimeRenderer canvas{16, 16};
        canvas.SetSize(32, 32);
        scene.background_ = Color{0.01f, 0.01f, 0.5f, 1};
        if (canvas.Render(scene, camera) != FrameStatus::RENDERED || !EM_ASM_INT({
                const copy = document.createElement("canvas");
                copy.width = copy.height = 32;
                const read               = copy.getContext("2d");
                read.drawImage(document.getElementById("canvas"), 0, 0);
                const center = read.getImageData(16, 16, 1, 1).data;
                const sky    = read.getImageData(0, 0, 1, 1).data;
                const left   = read.getImageData(9, 16, 1, 1).data;
                const right  = read.getImageData(22, 16, 1, 1).data;
                return left[0] > left[2] + 65 && right[2] > right[0] + 65 && center[0] > 120 &&
                       center[1] < 65 && sky[2] > 150 && sky[0] < 65;
            })) {
            std::fprintf(stderr, "WebGPU raster failed\n");
            emscripten_force_exit(1);
        }

        /*
         * Compare resource identity across a scalar-only edit on the same live
         * canvas. The browser owns one PSO and one group per active map set.
         */
        EM_ASM({
            const state       = Module.nxrCanvases.states.values().next().value;
            Module.cacheProbe = Array.of(
                state.pipeline, state.frame.group, state.groups.values().next().value.group);
        });
        graph.Set(surface, "metalness", 0.3f);
        mesh->SetMaterial(graph.Compile());
        if (canvas.Render(scene, camera) != FrameStatus::RENDERED || !EM_ASM_INT({
                const state = Module.nxrCanvases.states.values().next().value;
                const prior = Module.cacheProbe;
                delete Module.cacheProbe;
                return prior[0] == state.pipeline && prior[1] == state.frame.group &&
                       prior[2] == state.groups.values().next().value.group;
            })) {
            std::fprintf(stderr, "Redundant WebGPU pipeline or bind group\n");
            emscripten_force_exit(1);
        }

        /*
         * Switch to a purely angular emission, without changing the PBR pipeline.
         * A sixty-degree orthographic view gives equal red and blue in linear space.
         */
        ShaderGraph angular;
        mesh->SetMaterial(angular.Emission(angular.Mix({1, 0, 0}, {0, 0, 1}, angular.Facing())));
        OrthographicCamera probe;
        probe.position_.Set(1.7320508f, 0, 1);
        probe.LookAt(0, 0, 0);
        if (canvas.Render(scene, probe) != FrameStatus::RENDERED || !EM_ASM_INT({
                const target = document.createElement("canvas");
                target.width = target.height = 32;
                const context                = target.getContext("2d");
                context.drawImage(document.getElementById("canvas"), 0, 0);
                const pixel = context.getImageData(16, 16, 1, 1).data;
                return Math.abs(pixel[0] - 188) < 3 && Math.abs(pixel[2] - 188) < 3 && pixel[1] < 3;
            })) {
            std::fprintf(stderr, "WebGPU angular material failed\n");
            emscripten_force_exit(1);
        }
        std::printf("Verified canvas pixels and angular material\n");

        /*
         * Rasterization keeps the original power even on the constant socket.
         * Check sRGB codes for 0.25 and 0.0625 linear energy.
         */
        const auto power = angular.LightFalloff(0.25f, 4.f);
        mesh->SetMaterial(angular.Emission(
            {1, 0, 0.25f}, angular.Math("MULTIPLY", angular.Output(power, "constant"), 1.f)));
        if (canvas.Render(scene, probe) != FrameStatus::RENDERED || !EM_ASM_INT({
                const target = document.createElement("canvas");
                target.width = target.height = 32;
                const context                = target.getContext("2d");
                context.drawImage(document.getElementById("canvas"), 0, 0);
                const pixel = context.getImageData(16, 16, 1, 1).data;
                return Math.abs(pixel[0] - 137) < 3 && Math.abs(pixel[2] - 71) < 3 && pixel[1] < 3;
            })) {
            std::fprintf(stderr, "WebGPU forward falloff failed\n");
            emscripten_force_exit(1);
        }
        std::printf("Verified WebGPU forward Light Falloff\n");

        /*
         * Exercise both packed slope planes with a directional light. Reversing
         * the height field must brighten the center without replacing the canvas.
         */
        light->position_.Set(1, 0, 1);
        const auto relief = graph.Bump(ShaderLink{gradient, "value"}, 1.08f);
        mesh->SetMaterial(graph.Diffuse(0.8f, 0.f, relief));
        const auto readCenter = [&] {
            if (canvas.Render(scene, camera) != FrameStatus::RENDERED) {
                emscripten_force_exit(1);
            }
            return EM_ASM_INT({
                const copy = document.createElement("canvas");
                copy.width = copy.height = 32;
                const read               = copy.getContext("2d");
                read.drawImage(document.getElementById("canvas"), 0, 0);
                return read.getImageData(16, 16, 1, 1).data[0];
            });
        };
        const auto dim = readCenter();
        graph.Set(relief, "invert", true);
        mesh->SetMaterial(graph.Compile());
        const auto bright = readCenter();
        std::printf("WebGPU bump light %d inverted %d\n", dim, bright);
        if (bright < dim + 30) {
            std::fprintf(stderr, "WebGPU inverted slope failed\n");
            emscripten_force_exit(1);
        }

        /*
         * An orthonormal frame must not attenuate X when only the mesh width changes.
         */
        const auto texel = graph.ImageTexture(std::make_shared<Texture>(
            Image{
                {1, 1},
                {206, 160, 214, 255}
        },
            TextureColorSpace::LINEAR));
        const auto map   = graph.NormalMap(texel, 0.5f);
        light->position_.Set(1, 0.5f, 1);
        mesh->SetMaterial(graph.Diffuse(0.8f, 0.f, map));
        const auto original = readCenter();
        mesh->scale_.Set(3, 1, 1);
        const auto wider = readCenter();
        graph.Set(map, "convention", std::string{"DIRECTX"});
        mesh->SetMaterial(graph.Compile());
        const auto flipped = readCenter();
        std::printf("WebGPU normal light %d scaled %d flipped %d\n", original, wider, flipped);
        if (std::abs(original - wider) > 1 || flipped <= original + 5) {
            std::fprintf(stderr, "WebGPU normal frame failed\n");
            emscripten_force_exit(1);
        }
        mesh->scale_.Set(1, 1, 1);
        light->position_.Set(0, 0, 4);
        ShaderGraph spectral;
        spectral.SetBakeSize({17, 13});
        const auto tint = spectral.Blackbody(spectral.Remap(spectral.Gabor(), 1100.f, 1500.f));
        mesh->SetMaterial(spectral.Emission(tint, 0.16f));
        if (readCenter() < 170) {
            std::fprintf(stderr, "WebGPU spectral emission clipped\n");
            emscripten_force_exit(1);
        }

        /*
         * Rebuilding the 4D field changes its texture but must keep the
         * same layout and compiled program in the browser.
         */
        ShaderGraph animation;
        animation.SetBakeSize({32, 32});
        const auto cloud = animation.Noise4D(0.f, 3.f, 1.f);
        mesh->SetMaterial(animation.Emission(cloud));
        const auto reference = readCenter();
        EM_ASM(
            { Module.noisePipeline = Module.nxrCanvases.states.values().next().value.pipeline; });
        bool changed = false;
        for (int step = 1; step <= 5; ++step) {
            animation.Set(cloud, "w", 0.19f * float(step));
            mesh->SetMaterial(animation.Compile());
            changed |= std::abs(readCenter() - reference) > 4;
        }
        if (!changed || !EM_ASM_INT({
                const active = Module.nxrCanvases.states.values().next().value.pipeline;
                const same   = Object.is(Module.noisePipeline, active);
                delete Module.noisePipeline;
                return same;
            })) {
            std::fprintf(stderr, "WebGPU 4D field update failed\n");
            emscripten_force_exit(1);
        }
        std::printf("Verified WebGPU 4D updates and pipeline reuse\n");
        Test::CheckForwardGgx(canvas);
        Test::CheckForwardMix(canvas);
        /*
         * Read the same two linear probes as Dawn. Both fixed pipelines must
         * survive map resizes, material edits and complete shadow disablement.
         */
        EM_ASM({
            const state        = Module.nxrCanvases.states.values().next().value;
            Module.shadowProbe = Array.of(state.pipeline, state.shadowPipeline);
        });
        const auto readShadow = [&](const Scene& stage, const Camera& view) {
            if (canvas.Render(stage, view) != FrameStatus::RENDERED) {
                return std::array<int, 2>{-1, -1};
            }
            const int bytes = EM_ASM_INT({
                const state = Module.nxrCanvases.states.values().next().value;
                const copy  = document.createElement("canvas");
                copy.width = copy.height = 32;
                const read               = copy.getContext("2d");
                read.drawImage(state.canvas, 0, 0);
                const row = read.getImageData(16, 16, 11, 1).data;
                return row[0] | (row[40] << 8);
            });
            return std::array<int, 2>{bytes & 255, bytes >> 8};
        };
        if (!Test::CheckWebGpuShadows(canvas, readShadow) || !EM_ASM_INT({
                const state = Module.nxrCanvases.states.values().next().value;
                const old   = Module.shadowProbe;
                delete Module.shadowProbe;
                return Object.is(old[0], state.pipeline) && Object.is(old[1], state.shadowPipeline);
            })) {
            std::fprintf(stderr, "WebGPU shadow verification failed\n");
            emscripten_force_exit(1);
        }

        /*
         * Keep the graph and the device pipeline alive while changing two
         * independent object uniforms between browser canvas submissions.
         */
        ShaderGraph objects;
        const auto  info = objects.ObjectInfo();
        mesh->SetMaterial(objects.Emission(info.color_, info.alpha_));
        EM_ASM(
            { Module.objectPipeline = Module.nxrCanvases.states.values().next().value.pipeline; });
        for (int i = 1; i <= 8; ++i) {
            const float red     = float(i) / 8.f;
            const float alpha   = i % 2 ? 0.5f : 0.75f;
            mesh->object_color_ = {red, 0.25f, 0.5f, alpha};
            const auto expected =
                int(std::lround(255.f * (1.055f * std::pow(red * alpha, 1.f / 2.4f) - 0.055f)));
            if (std::abs(readCenter() - expected) > 1 || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(stderr, "WebGPU Object Info update failed at %d\n", i);
                emscripten_force_exit(1);
            }
        }
        std::printf("Verified WebGPU Object Info, 8 edits and pipeline reuse\n");

        /*
         * A nonuniform scale separates direction-based forward normals
         * from inverse-transpose path normals. Reuse one canvas and graph
         * so a stale or overwritten matrix cannot pass this readback.
         */
        const auto normal = objects.VectorTransform({1, 1, 0}, "OBJECT", "WORLD", "NORMAL");
        mesh->SetMaterial(objects.Emission(normal));
        for (unsigned i = 1; i <= 8; ++i) {
            const float scale = float(i) * 0.25f;
            mesh->scale_.Set(scale, 1, 1);
            const float red = scale / std::sqrt(1.f + scale * scale);
            const int   expected =
                int(std::lround(255.f * (1.055f * std::pow(red, 1.f / 2.4f) - 0.055f)));
            if (std::abs(readCenter() - expected) > 1 || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(stderr, "WebGPU Vector Transform failed at %u\n", i);
                emscripten_force_exit(1);
            }
        }
        std::printf("Verified WebGPU Vector Transform, 8 edits and pipeline reuse\n");

        /*
         * Alternate space and distance without replacing the canvas pipeline.
         * A short red normal distinguishes normalization from scalar gain.
         */
        mesh->object_color_ = {0.5f, 0, 0, 1};
        const auto delta    = objects.Displacement(0.f, 0.f, 1.f, "OBJECT", info.color_);
        const auto display  = objects.EmissionNode(delta);
        for (unsigned i = 1; i <= 8; ++i) {
            const float height = float(i) / 16.f;
            const float sx     = 1.f + float(i) / 8.f;
            mesh->scale_.Set(sx, 1, 1);
            objects.Set(delta.first, "height", height);
            objects.SetProperty(delta.first, "space", std::string{i % 2 ? "OBJECT" : "WORLD"});
            mesh->SetMaterial(objects.Compile(display));
            const float red = i % 2 ? height * sx : height;
            const auto  expected =
                int(std::lround(255.f * (1.055f * std::pow(red, 1.f / 2.4f) - 0.055f)));
            if (std::abs(readCenter() - expected) > 1 || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(stderr, "WebGPU Displacement failed at %u\n", i);
                emscripten_force_exit(1);
            }
        }
        mesh->scale_.Set(1, 1, 1);
        /*
         * Only the analytic primary UV signal is present. No base map
         * supplies coordinates to this draw. The U gradient must increase
         * across the center of the mesh under the same device pipeline.
         */
        const auto sourceUV = objects.Add(NodeKind::UV_MAP);
        const auto u        = objects.SplitXyz(ShaderLink{sourceUV, "uv"})[0];
        mesh->SetMaterial(
            objects.Emission(objects.Displacement(u, 0.f, 1.f, "WORLD", info.color_)));
        if (readCenter() < 175 || !EM_ASM_INT({
                const copy = document.createElement("canvas");
                copy.width = copy.height = 32;
                const read               = copy.getContext("2d");
                read.drawImage(document.getElementById("canvas"), 0, 0);
                const left  = read.getImageData(12, 16, 1, 1).data[0];
                const right = read.getImageData(20, 16, 1, 1).data[0];
                return right > left + 25 &&
                       Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
            })) {
            std::fprintf(stderr, "WebGPU UV height failed\n");
            emscripten_force_exit(1);
        }
        std::printf("Verified WebGPU analytic UV height and pipeline reuse\n");

        /*
         * The green displacement decreases as the blue input grows because
         * a plane uses texture coordinates with V increasing downward.
         */
        const auto vectorOffset = objects.VectorDisplacement(0.5f, 0.5f, 1.f);
        const auto green        = objects.SplitXyz(vectorOffset)[1];
        const auto offsetOutput = objects.EmissionNode(objects.Sum(green, 0.5f));
        mesh->scale_.Set(1, 1, 1);
        for (unsigned edit = 1; edit <= 8; ++edit) {
            const float distance = float(edit) / 10.f;
            objects.Set(vectorOffset.first, "vector", Color{0.5f, 0.5f, distance});
            mesh->SetMaterial(objects.Compile(offsetOutput));
            const float linear = 1.f - distance;
            const int   expected =
                int(std::lround(255.f * (1.055f * std::pow(linear, 1.f / 2.4f) - 0.055f)));
            if (std::abs(readCenter() - expected) > 1 || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(stderr, "WebGPU Vector Displacement failed at %u\n", edit);
                emscripten_force_exit(1);
            }
        }
        std::printf("Verified WebGPU Vector Displacement, 8 edits and pipeline reuse\n");

        /*
         * A reversed U direction yields -X for a matched name, while the
         * raster fallback for an absent attribute is +X. Reuse the active
         * pipeline and restore the original plane after the last read.
         */
        const auto originalMesh = mesh->GetGeometry();
        const auto flippedMesh  = std::make_shared<PlaneGeometry>(1.8f, 1.8f);
        for (auto& vertex : flippedMesh->EditVertices()) {
            vertex.uv_.x_ = 1.f - vertex.uv_.x_;
        }
        flippedMesh->MarkNeedsUpdate();
        flippedMesh->SetUvLayerName("Detail");
        mesh->SetGeometry(flippedMesh);
        /*
         * Resolve a named UV and a separately animated object property from
         * the same program. Changing the name must not replace the pipeline.
         */
        const auto named       = objects.Attribute("Detail");
        const auto gain        = objects.Attribute("Gain", "OBJECT");
        const auto signal      = objects.Math("MULTIPLY_ADD", named.factor_, gain.factor_, 0.125f);
        const auto namedOutput = objects.EmissionNode({1, 1, 1}, signal);
        for (unsigned edit = 0; edit < 8; ++edit) {
            const float level = float(edit + 1) * 0.0625f;
            mesh->attributes_.Set("Gain", level);
            objects.SetProperty(
                named.color_.first, "attributeName", std::string{edit % 2 ? "Gone" : "Detail"});
            mesh->SetMaterial(objects.Compile(namedOutput));
            const auto red = 0.125f + (edit % 2 ? 0.f : level / 3.f);
            const auto expected =
                int(std::lround(255.f * (1.055f * std::pow(red, 1.f / 2.4f) - 0.055f)));
            if (std::abs(readCenter() - expected) > 1 || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(stderr, "WebGPU Attribute failed at %u\n", edit);
                emscripten_force_exit(1);
            }
        }
        std::printf("Verified WebGPU Attribute, 8 edits and pipeline reuse\n");
        /*
         * The camera field changes while the light remains constant. Hiding
         * the receiver exposes the sky through the real browser render pass.
         */
        ShaderGraph skies;
        const auto  sun       = skies.BackgroundNode({0, 0, 1});
        const auto  visible   = skies.BackgroundNode({1, 0, 0});
        const auto  skyOutput = skies.WorldOutput(skies.MixShader(sun, visible, skies.LightPath()));
        mesh->visible_        = false;
        for (unsigned i = 1; i <= 8; ++i) {
            const float level = float(i) / 8.f;
            skies.Set(visible, "strength", level);
            scene.SetWorld(skies.CompileWorld(skyOutput));
            const auto expected =
                int(std::lround(255.f * (1.055f * std::pow(level, 1.f / 2.4f) - 0.055f)));
            const auto actual = readCenter();
            if (std::abs(actual - expected) > 1 || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(
                    stderr, "WebGPU World Output expected %d, read %d\n", expected, actual);
                emscripten_force_exit(1);
            }
        }
        mesh->visible_ = true;
        scene.SetWorld({});
        std::printf("Verified WebGPU World Output, 8 sky edits and pipeline reuse\n");
        /*
         * Move the projected diagonal away from the center sample. Both
         * world- and pixel-sized lines must cross it on alternate edits.
         */
        const auto edge       = objects.Wireframe();
        const auto edgeOutput = objects.EmissionNode(edge);
        mesh->position_.x_    = 0.35f;
        for (unsigned edit = 0; edit < 8; ++edit) {
            const bool pixels = (edit / 2) % 2 != 0;
            objects.SetProperty(edge.first, "usePixelSize", pixels);
            objects.Set(edge.first, "size", edit % 2 ? (pixels ? 18.f : 1.25f) : 0.01f);
            mesh->SetMaterial(objects.Compile(edgeOutput));
            const int expected = edit % 2 ? 255 : 0;
            if (std::abs(readCenter() - expected) > 1 || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(stderr, "WebGPU Wireframe failed at %u\n", edit);
                emscripten_force_exit(1);
            }
        }
        mesh->position_.x_ = 0;
        std::printf("Verified WebGPU Wireframe, 8 width edits and pipeline reuse\n");
        /*
         * EEVEE uses the diffuse result for both Toon axes. Compare against
         * the same camera and lighting while varying the cone and tint.
         */
        const auto cartoon = objects.ToonNode();
        for (unsigned edit = 0; edit < 8; ++edit) {
            const Color paint{0.125f + 0.09375f * edit, 0.5f, 0.25f};
            mesh->SetMaterial(objects.Diffuse(paint));
            const auto diffuse = readCenter();
            objects.Set(cartoon, "color", paint);
            objects.Set(cartoon, "size", float(edit) / 8.f);
            objects.Set(cartoon, "smooth", 1.f - float(edit) / 8.f);
            objects.SetProperty(cartoon, "component", std::string{edit % 2 ? "GLOSSY" : "DIFFUSE"});
            mesh->SetMaterial(objects.Compile(cartoon));
            if (diffuse <= 0 || readCenter() != diffuse || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(stderr, "WebGPU Toon failed at %u\n", edit);
                emscripten_force_exit(1);
            }
        }
        std::printf("Verified WebGPU Toon, 8 component and tint edits and pipeline reuse\n");
        const auto tangentInput  = objects.UvTangent("Detail");
        const auto tangentOutput = objects.EmissionNode(
            objects.VectorMath("MULTIPLY_ADD", tangentInput, glm::vec3{0.375f}, glm::vec3{0.5f}));
        for (unsigned edit = 0; edit < 8; ++edit) {
            objects.SetProperty(
                tangentInput.first, "uvMap", std::string{edit % 2 ? "UV0" : "Detail"});
            mesh->SetMaterial(objects.Compile(tangentOutput));
            const int expected = edit % 2 ? 240 : 99;
            if (std::abs(readCenter() - expected) > 1 || !EM_ASM_INT({
                    return Module.objectPipeline ==
                           Module.nxrCanvases.states.values().next().value.pipeline;
                })) {
                std::fprintf(stderr, "WebGPU Tangent failed at %u\n", edit);
                emscripten_force_exit(1);
            }
        }
        mesh->SetGeometry(originalMesh);
        std::printf("Verified WebGPU Tangent, 8 edits and pipeline reuse\n");
        mesh->object_color_ = {1, 0.25f, 0.5f, 0.75f};
        EM_ASM({ delete Module.objectPipeline; });
        std::printf("Verified WebGPU Displacement, 8 edits and pipeline reuse\n");
        graph.SetSurface(surface);
        graph.Set(surface, "metalness", 0.f);
        mesh->SetMaterial(graph.Compile());

        /*
         * A small front-facing dielectric response should be 4 percent at the
         * center while leaving both lateral ramp probes visible.
         */
        const auto axis  = angular.VectorTransform({0, 0, -1}, "OBJECT", "CAMERA", "VECTOR");
        const auto scale = angular.Multiply(angular.SplitXyz(axis)[2], angular.ObjectInfo().alpha_);
        const auto marker = scene.CreateChild<Mesh>(
            std::make_shared<PlaneGeometry>(0.4f, 0.4f),
            angular.Emission(angular.Fresnel(), scale));
        marker->scale_.Set(1, 1, 2);
        marker->object_color_.a_ = 0.5f;
        marker->position_.z_     = 0.1f;
        (void)renderer.RenderAsync(scene, camera, {.complete_ = Test::Complete});
    });
    emscripten_exit_with_live_runtime();
    return 0;
}

/**
 * @file feature-modes.cc
 * @brief Link the public scene and material API with each optional rendering path.
 */

#include "nerion-render/render.h"
#include "nerion-render/system-support.h"

#include <array>
#include <iostream>
#include <stdexcept>
#include <memory>
#include <string_view>

/**
 * @brief Render an emissive plane through the enabled public entry points.
 * @param argc Argument count including the executable name.
 * @param argv Pass --webgpu-compute to require the native compute path.
 * @return Zero when the published material and enabled frame paths are usable.
 */
int main(int argc, char** argv) {
    using namespace XOS::Nerion;

    /*
     * Use both public queries even when neither implementation is linked.
     */
#if defined(NXR_RENDER_DISABLE_PATH_TRACING)
    if (GetTraceSupport() != XOS::SystemSupport::UNSUPPORTED ||
        GetTraceSupport(TraceBackend::CPU) != XOS::SystemSupport::UNSUPPORTED) {
        return 12;
    }
#else
    if (GetTraceSupport(TraceBackend::CPU) != XOS::SystemSupport::SUPPORTED) {
        return 13;
    }
#endif
#if defined(NXR_RENDER_DISABLE_REALTIME)
    if (GetRenderSupport() != XOS::SystemSupport::UNSUPPORTED) {
        return 14;
    }
#endif
    ShaderGraph graph;
    Scene       scene;
    auto        mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(4, 4), graph.Emission({1, 0, 0}));
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 3);
    if (!mesh || !mesh->GetMaterial().Standard()) {
        return 1;
    }

    /*
     * Configuration must remain usable when no frame passes or devices are linked.
     * An invalid edit must fail before the first render.
     */
    try {
        scene.SetSsaa({.samples_ = 3});
        return 9;
    } catch (const std::invalid_argument&) {
        /*
         * No three-sample jitter pattern exists.
         */
    }
    scene.SetSsaa({.samples_ = 1});
    scene.SetPostEffects(
        {PostEffect::Ssao(),
         PostEffect::Sao(),
         PostEffect::Gtao(),
         PostEffect::Ssr(),
         PostEffect::Outline({})});
    if (scene.PostEffects().size() != 5) {
        return 10;
    }
    scene.SetPostEffects({});

    /*
     * Sample an interior point of the identity lattice to check trilinear interpolation.
     */
    PostGraph       grade;
    const auto      identity = grade.Compile(grade.Image(), 2);
    const glm::vec3 input{0.25f, 0.5f, 0.75f};
    if (!identity || identity->Sample(input) != input) {
        return 11;
    }

    /*
     * Move the original plane outside the frustum. Only the shared morph
     * evaluation can return the emissive surface to the camera.
     */
    std::array<MorphTarget, 1> targets;
    targets.front().name_ = "Center";
    targets.front().positions_.assign(4, Vec3{-8, 0, 0});
    mesh->SetMorphTargets(targets);
    mesh->position_.Set(4, 0, 0);
    mesh->SetMorphWeight("Center", 0.5f);
    const bool compute = argc == 2 && std::string_view{argv[1]} == "--webgpu-compute";
    if (argc != 1 && !compute) {
        return 6;
    }
    std::cout << "scene";
#if !defined(NXR_RENDER_DISABLE_REALTIME)
    RealtimeRenderer raster{8, 8};
    const auto       frame = raster.RenderToImage(scene, camera);
    if (frame.pixels_.size() != 256 || frame.pixels_.front() < 128 || frame.pixels_[1] != 0) {
        return 2;
    }
    std::cout << " realtime";
    ViewportRenderer viewport{8, 8};
    viewport.SetWorkbench();
    const auto studio = viewport.Render(scene, camera);
    if (studio.pixels_.size() != 256 || studio.pixels_.front() == 0) {
        return 5;
    }
    std::cout << " workbench";
#if defined(NXR_RENDER_HAS_DAWN)
    WebGpuRenderer dawn{8, 8};
    const auto     web = dawn.RenderToImage(scene, camera);
    if (web.pixels_.size() != 256 || web.pixels_.front() < 128 || web.pixels_[1] != 0) {
        return 3;
    }
    std::cout << " dawn";
#endif
#endif
#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
    Renderer tracer;
    tracer.SetSize(8, 8);
    tracer.SetSampling(1, 0);
    const auto trace = tracer.Render(scene, camera);
    if (!trace || trace.linear_pixels_.size() != 64 || trace.linear_pixels_.front().r_ < 0.99f ||
        trace.linear_pixels_.front().g_ != 0) {
        return 4;
    }
    std::cout << " path_tracing";
    if (compute) {
        /*
         * Require actual dispatch even when a different device is available for AUTO.
         * The trace-only build must work without a preceding raster submission.
         */
        tracer.options_.backend_ = TraceBackend::WEBGPU_COMPUTE;
        const auto frame         = tracer.Render(scene, camera);
        if (!frame || frame.backend_ != TraceBackend::WEBGPU_COMPUTE ||
            frame.linear_pixels_.size() != 64 || frame.linear_pixels_.front().r_ < 0.99f ||
            frame.linear_pixels_.front().g_ != 0) {
            return 7;
        }
        std::cout << " webgpu_compute";
    }
#else
    if (compute) {
        return 8;
    }
#endif
    std::cout << '\n';
    return 0;
}

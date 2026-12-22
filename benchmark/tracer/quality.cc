// Shared material chart for Blender EEVEE and Cycles. See quality.py.
#include "components/nerion/isolated.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/light/directional.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/primitives.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/tracer/tracer.h"

#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace XOS::Nerion;

int main(int argc, char** argv) try {
    if (argc != 3) {
        throw std::invalid_argument("nerion_quality BACKEND OUTPUT.rgba");
    }
    const std::string_view mode{argv[1]};
    constexpr PixelSize size{384, 160};
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    scene.SetHighQualityRendering();
    scene.SetMsaaSamples(4);
    OrthographicCamera camera{-2.4f, 2.4f, 1, -1};
    camera.position_.z_ = 5;
    auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 2.0f);
    sun->position_.Set(-1, 2, 3);
    auto sphere = Geometry::Sphere(0.68f, 128, 64);
    for (int i = 0; i < 3; ++i) {
        MeshStandardMaterial m;
        m.color_ = {0.72f, 0.26f, 0.08f, 1};
        m.roughness_ = i == 0 ? 0.85f : 0.35f;
        m.metalness_ = i == 2 ? 1.0f : 0.0f;
        scene.CreateChild<Mesh>(sphere, m)->position_.x_ = 1.55f * (i - 1);
    }
    Image image;
    if (mode == "d3d12" || mode == "vulkan" || mode == "metal" || mode == "gles") {
        Isolated renderer{{.backend_ = mode == "d3d12" ? Backend::D3D12 :
                                       mode == "vulkan" ? Backend::VULKAN :
                                       mode == "gles" ? Backend::GLES : Backend::METAL}};
        std::cout << renderer.GetDriverName() << '\n';
        renderer.SetOutputTransform({.srgb_ = true});
        image = renderer.RenderToImage(scene, camera, size);
    } else {
        TraceOptions options;
        options.size_ = size;
        options.samples_per_pixel_ = 64;
        options.max_bounces_ = 4;
        options.denoise_ = false;
        options.filmic_ = false;
        if (mode == "cpu") options.backend_ = TraceBackend::CPU;
        else if (mode == "cuda") options.backend_ = TraceBackend::CUDA;
        else if (mode == "d3d12-compute") options.backend_ = TraceBackend::D3D12_COMPUTE;
        else if (mode == "directx") options.backend_ = TraceBackend::DIRECTX_COMPUTE;
        else if (mode == "vulkan-native") options.backend_ = TraceBackend::VULKAN_RAY_TRACING;
        else if (mode == "vulkan-compute") options.backend_ = TraceBackend::VULKAN_COMPUTE;
        else if (mode == "metal-native") options.backend_ = TraceBackend::METAL_RAY_TRACING;
        else if (mode == "metal-compute") options.backend_ = TraceBackend::METAL_COMPUTE;
        else throw std::invalid_argument("Unknown quality backend");
        options.require_gpu_integration_ = mode != "cpu";
        std::promise<TraceResult> done;
        auto future = done.get_future();
        auto stop = Tracer::RenderAsync(scene, camera, options, [&](TraceResult r) {
            done.set_value(std::move(r));
        });
        auto result = future.get();
        if (!result || result.backend_ != options.backend_ ||
            (options.require_gpu_integration_ && !result.gpu_integration_)) {
            throw std::runtime_error("Trace failed or unexpected backend: " + result.error_);
        }
        image = std::move(result.image_);
    }
    if (image.size_ != size || image.pixels_.size() != size.width_ * size.height_ * 4) {
        throw std::runtime_error("Unexpected output size");
    }
    std::ofstream out(argv[2], std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.write(reinterpret_cast<const char*>(image.pixels_.data()), image.pixels_.size());
    out.close();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

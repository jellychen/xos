/**
 * @file render-tests.cc
 * @brief Exercise graph invariants and render the same scene on selected devices.
 */

#include "../../components/nerion-render/render.h"
#include "playback-material.h"
#if defined(NXR_RENDER_HAS_DAWN)
#include "webgpu-shadows.h"
#endif
#include "../../components/nerion-render/utils/write-png.h"
#include "../../components/nerion-render/adapter/pipeline-lru.h"
#include "../../components/nerion-render/tracer/pipeline-cache.h"
#include "../../components/nerion-render/tracer/mesh-topology.h"
#include "../../components/nerion-render/svm/geometry-fields.h"
#include "../../components/nerion-render/svm/object-binding.h"
#include "../../components/nerion-render/svm/program-key.h"
#include "../../components/nerion-render/scene/image-sampler.h"
#include "../../components/nerion-render/tracer/trace-bsdf.h"
#include "../../components/nerion-render/tracer/trace-device-scene.h"
#include "../../components/nerion-render/tracer/trace-emitters.h"
#include "../../components/nerion-render/svm/closure-set.h"
#include "../../components/nerion-render/svm/conductor.h"
#include "../../components/nerion-render/svm/forward/closure-lookup.h"
#include <glm/gtc/packing.hpp>
#if defined(NXR_RENDER_HAS_D3D12)
#include "../../components/nerion-render/adapter/backend/d3d12/lit-material.h"
#include "../../components/nerion-render/svm/opcode.h"
#include <cstring>
#endif
#include "forward-ggx.h"
#include "operators.h"
#include "node-audit.h"
#include "reference/render.h"
#include "reference/packet.h"
#include "../../common/files/temporary-directory.h"

#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <atomic>
#include <future>
#include <filesystem>
#include <fstream>
#include <latch>
#include <chrono>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::Test {

/**
 * @brief Keep checks enabled in release builds.
 * @param condition Required invariant.
 * @param message Failure diagnostic.
 * @throws std::runtime_error If the invariant fails.
 */
void Check(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string{message});
    }
}

/**
 * @brief Verify that graph errors fail before mutation.
 * @tparam Action Callable performing one invalid edit.
 * @param action Invalid edit to attempt.
 * @throws std::runtime_error If the edit succeeds.
 */
template <typename Action>
void Reject(const Action& action) {
    try {
        action();
    } catch (const std::logic_error&) {
        return;
    }
    throw std::runtime_error("Invalid shader edit succeeded");
}

/**
 * @brief Check recycled storage, graph ownership, cycle detection and immutable publication.
 * @return Published material which outlives both authoring graphs.
 */
MeshMaterial CheckGraph() {
    auto        pool = std::make_shared<ShaderNodePool>();
    ShaderGraph graph{pool}, other{pool};
    const auto  color  = graph.Add(NodeKind::COLOR);
    const auto  scalar = graph.Add(NodeKind::NUMBER);
    const auto  math   = graph.Add(NodeKind::MATH);
    const auto  bsdf   = graph.Add(NodeKind::PRINCIPLED);
    const auto  orphan = graph.Add(NodeKind::CHECKER);
    Reject([&] { (void)graph.Compile(); });
    Reject([&] { (void)graph.Add("Missing"); });
    Reject([&] { graph.Remove(graph.Output()); });
    Reject([&] { graph.Set(bsdf, "roughness", Color{}); });
    Reject([&] { graph.Set(bsdf, "roughness", std::numeric_limits<float>::infinity()); });
    Reject([&] { graph.SetProperty(math, "operation", "INVALID"); });
    Reject([&] { graph.Connect(color, "color", graph.Output(), "surface"); });
    Reject([&] { graph.Connect(bsdf, "surface", other.Output(), "surface"); });
    Reject([&] { graph.Connect(scalar, "value", bsdf, "missing"); });

    /*
     * The disconnected procedural node must have no effect on native compatibility.
     */
    graph.SetOutput(color, "color", Color{0.85f, 0.04f, 0.02f, 1});
    graph.SetOutput(scalar, "value", 0.8f);
    graph.SetProperty(math, "operation", "MULTIPLY");
    graph.Connect(scalar, "value", math, "value");
    graph.Connect(math, "value", bsdf, "roughness");
    graph.Connect(color, "color", bsdf, "baseColor");
    graph.SetSurface(bsdf);
    const auto parent = graph.Add(NodeKind::MATH);
    graph.Connect(math, "value", parent, "value");
    Reject([&] { graph.Connect(parent, "value", math, "value"); });
    Reject([&] { graph.Connect(math, "value", math, "value"); });
    auto surface = graph.Compile();
    surface.MarkNeedsUpdate();
    Check(
        surface.shader_program_ && surface.Published().shader_program_ == surface.shader_program_,
        "Graph did not survive publication");
    Check(
        surface.Standard() && surface.Standard()->roughness_ == 0.4f,
        "Uniform math or failed connection changed the graph");
    const auto vector = graph.Add(NodeKind::VECTOR_MATH);
    Reject([&] { graph.Connect(vector, "value", bsdf, "roughness"); });
    Reject([&] { (void)graph.Bake(vector, "value", {1, 1}); });
    graph.SetProperty(vector, "operation", "LENGTH");
    graph.Connect(vector, "value", bsdf, "roughness");
    graph.SetProperty(vector, "operation", "ADD");
    Reject([&] { (void)graph.Compile(); });
    graph.Connect(math, "value", bsdf, "roughness");
    graph.Remove(orphan);
    graph.Remove(color);
    const auto replacement = graph.Add(NodeKind::COLOR);
    Check(
        color != replacement && !graph.Get(bsdf).links_.contains("baseColor"),
        "Removed node retained consumers");
    Reject([&] { (void)graph.Get(color); });
    graph.Disconnect(bsdf, "roughness");
    Check(
        graph.Compile().Standard()->roughness_ == 0.5f && surface.color_.r_ == 0.85f,
        "Disconnected input or immutable snapshot changed");
    return surface;
}

/**
 * @brief Exercise fan-out, closure addition and GLM-driven texture views in native graphs.
 * @throws std::runtime_error If compilation drops energy, changes UVs or aliases node edits.
 */
void CheckLayers() {
    /*
     * Reuse a single mixed color in two closures to exercise a shared dependency.
     */
    ShaderGraph graph;
    const auto  mix      = graph.Add(NodeKind::MIX_COLOR);
    const auto  diffuse  = graph.Add(NodeKind::DIFFUSE);
    const auto  emission = graph.Add(NodeKind::EMISSION);
    const auto  sum      = graph.Add(NodeKind::ADD_SURFACE);
    graph.Set(mix, "colorA", Color{1, 0, 0});
    graph.Set(mix, "colorB", Color{0, 1, 0});
    graph.Set(mix, "factor", 0.25f);
    graph.Set(emission, "strength", 2.f);
    graph.Connect(mix, "color", diffuse, "color");
    graph.Connect(mix, "color", emission, "color");
    graph.Connect(diffuse, "surface", sum, "first");
    graph.Connect(emission, "surface", sum, "second");
    graph.SetSurface(sum);
    const auto layered = graph.Compile();
    Check(
        layered.Standard() && layered.color_.r_ == 0.75f &&
            layered.Standard()->emissive_.g_ == 0.5f,
        "Shared dependency lost its contribution");

    /*
     * The mapping changes the view, retaining the original image and its samples.
     * Changing the source frame later must leave the frozen mapping intact.
     */
    const auto uv      = graph.Add(NodeKind::COORDINATES);
    const auto mapping = graph.Add(NodeKind::MAPPING);
    const auto image   = graph.Add(NodeKind::IMAGE);
    const auto texture = Texture::Checkerboard();
    graph.SetImage(image, texture);
    graph.Set(mapping, "scale", glm::vec3{2, 3, 1});
    graph.Set(mapping, "offset", glm::vec3{0.5f, 0.25f, 0});
    graph.Connect(uv, "uv", mapping, "vector");
    graph.Connect(mapping, "vector", image, "vector");
    graph.Connect(image, "color", diffuse, "color");
    graph.SetSurface(diffuse);
    const auto mapped = graph.Compile();
    Reject([&] { graph.Connect(uv, "Object", mapping, "vector"); });
    Check(
        mapped.map_ && Texture::ImageSource(mapped.map_) == texture &&
            mapped.map_->Coordinates().scale_.y_ == 3 &&
            mapped.map_->Coordinates().offset_.x_ == 0.5f &&
            graph.Compile().shader_program_ == mapped.shader_program_,
        "Invalid coordinate mapping or silent object-to-UV conversion");
}

/**
 * @brief Verify that transforms, camera basis and the shaded side agree in right-handed GLM.
 */
void CheckSpace() {
    Scene      scene;
    const auto root = scene.CreateChild<Group>();
    root->SetMatrix(glm::translate(glm::mat4{1}, glm::vec3{2, 1, 0}));
    const auto light = root->CreateChild<DirectionalLight>();
    light->position_.Set(glm::vec3{0, 0, 3});
    light->target_.Set(glm::vec3{0, 0, 0});
    light->SetQuaternion(glm::angleAxis(0.5f, glm::vec3{0, 1, 0}));
    const auto origin = light->WorldMatrix() * glm::vec4{0, 0, 0, 1};
    Check(
        glm::vec3{origin} == glm::vec3{2, 1, 3} &&
            light->WorldPosition().ToGlm() == glm::vec3{origin},
        "World placement does not match the GLM basis");
    PerspectiveCamera camera{60, 2, 0.2f, 100};
    const auto        pose = camera.Pose();
    Check(
        pose.eye_.ToGlm() == glm::vec3{0} && pose.up_.ToGlm() == glm::vec3{0, 1, 0} &&
            pose.forward_.ToGlm() == glm::vec3{0, 0, -1} && camera.AspectRatio() == 2 &&
            camera.NearPlane() == 0.2f,
        "Unexpected camera axes or lens order");
    camera.position_.Set(2, 1, 5);
    camera.LookAt(0, 1, 5);
    camera.position_.Set(7, 3, -4);
    Check(camera.Pose().forward_.ToGlm() == glm::vec3{-2, 0, 0}, "Translation rotated camera");
    std::vector<Object3D*> order;
    scene.Traverse([&](Object3D& node) { order.push_back(&node); });
    Check(
        order == std::vector<Object3D*>{&scene, root.get(), light.get()}, "Wrong traversal order");
    root->visible_ = false;
    order.clear();
    scene.TraverseVisible([&](Object3D& node) { order.push_back(&node); });
    Check(order == std::vector<Object3D*>{&scene}, "Hidden subtree was traversed");
}

/**
 * @brief Select a small reproducible image with at least two host work tiles.
 * @return Renderer configured for CPU integration.
 */
Renderer Host() {
    Renderer renderer;
    renderer.SetSize(40, 32);
    renderer.SetSampling(4, 2);
    Check(renderer.options_.backend_ == TraceBackend::CPU, "Expected portable default device");
    renderer.options_.cpu_threads_ = 2;
    return renderer;
}

/**
 * @brief Compare every linear channel including coverage without masking or tone mapping.
 * @param frame Native frame from the renderer under test.
 * @param reference Independent frame from the exported graph.
 * @param label Probe name included in the discrepancy log.
 * @param engine Name of the trusted renderer used for the reference.
 * @throws std::runtime_error For invalid pixels or an absolute error exceeding the threshold.
 */
void CheckReferenceFrame(
    const TraceResult& frame,
    const TraceResult& reference,
    std::string_view   label,
    std::string_view   engine = "Cycles") {
    Check(bool(reference), reference.error_);
    Check(
        !frame.linear_pixels_.empty() &&
            frame.linear_pixels_.size() == reference.linear_pixels_.size(),
        "Mismatched reference extent");

    /*
     * Report the worst channel over every pixel, including the boundary.
     */
    float       maximum = 0;
    std::size_t worst   = 0;
    for (std::size_t i = 0; i < frame.linear_pixels_.size(); ++i) {
        const auto a = frame.linear_pixels_[i], b = reference.linear_pixels_[i];
        for (const float delta : {a.r_ - b.r_, a.g_ - b.g_, a.b_ - b.b_, a.a_ - b.a_}) {
            Check(std::isfinite(delta), "Nonfinite graph response");
            if (std::abs(delta) > maximum) {
                maximum = std::abs(delta);
                worst   = i;
            }
        }
    }
    std::cout << label << " " << engine << " RGBA max " << maximum << '\n';
    if (maximum >= 1.e-4f) {
        /*
         * Report the pixel that triggered the failure. Uniform illumination
         * can still give localized errors at visibility discontinuities.
         */
        const auto a = frame.linear_pixels_[worst];
        const auto b = reference.linear_pixels_[worst];
        std::cerr << "Pixel " << worst << " RGB native " << a.r_ << " " << a.g_ << " " << a.b_
                  << " reference " << b.r_ << " " << b.g_ << " " << b.b_ << '\n';
    }
    Check(maximum < 1.e-4f, "Graph response differs from the reference");
}

/**
 * @brief Exercise independent UV views, a mixed image table and complete fallback at capacity.
 * @param backend Integrator used for the per-pixel and replacement checks.
 * @throws std::runtime_error For a duplicated image, stale frame or invalid resource address.
 */
void CheckTraceImages(TraceBackend backend) {
    const auto green = std::make_shared<const Texture>(
        Image{
            {1, 1},
            {0, 128, 0, 255}
    },
        TextureColorSpace::SRGB);
    const auto red  = Texture::FromRgba16f({1, 1}, {0x4000, 0, 0, 0x3c00});
    const auto view = Texture::WithCoordinates(
        green,
        {
            .offset_ = {0.25f, 0.f}
    });
    ShaderGraph graph;
    Scene       scene;
    const auto  panel = std::make_shared<PlaneGeometry>(2, 2);
    const auto  add   = [&](float x, const auto& source) {
        const auto mesh =
            scene.CreateChild<Mesh>(panel, graph.Emission(graph.ImageTexture(source)));
        mesh->position_.Set(x, 0, 0);
        return mesh;
    };
    add(-2.f, green);
    const auto center = add(0.f, red);
    add(2.f, view);
    OrthographicCamera camera{-3, 3, 1, -1, 0.1f, 10};
    camera.position_.Set(0, 0, 3);
    auto renderer = Host();
    renderer.SetSize(24, 8);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;

    if (backend == TraceBackend::CPU) {
        auto capture = Detail::CaptureTraceScene(scene, camera, renderer.options_);
        Detail::PrepareTraceGeometry(capture, {});
        const auto pack = [&](unsigned limit) {
            std::string_view reason;
            auto             packed = Detail::PackTraceDeviceScene(
                capture, {}, TraceBackend::METAL_COMPUTE, reason, limit);
            Check(packed.has_value(), reason);
            return std::move(*packed);
        };
        const auto indexed  = pack(2);
        const auto fallback = pack(1);
        const auto packed   = pack(0);
        Check(
            indexed.images_.size() == 2 && indexed.vertices_.size() < packed.vertices_.size(),
            "Image table duplicated a UV view or kept inline pixels");
        Check(
            fallback.images_.empty() && fallback.materials_ == packed.materials_ &&
                fallback.vertices_ == packed.vertices_,
            "Image table overflow partially switched storage");
    }
    const auto sample = [&] {
        const auto frame = renderer.Render(scene, camera);
        Check(bool(frame) && frame.backend_ == backend, frame.error_);
        Check(
            frame.device_ && frame.bindless_texture_count_ ==
                                 (frame.device_->bindless_texture_limit_ >= 2 ? 2u : 0u),
            "Unexpected image count or path texture binding mode");
        for (auto index : {4, 20}) {
            const auto value = frame.linear_pixels_.at(index);
            Check(
                std::abs(value.g_ - 0.2158605f) < 1.e-5f && value.r_ == 0,
                "Incorrect sRGB image binding");
        }
        return frame.linear_pixels_.at(12);
    };
    const auto first = sample();
    const auto blue  = Texture::FromRgba16f({1, 1}, {0, 0, 0x4000, 0x3c00});
    center->SetMaterial(graph.Emission(graph.ImageTexture(blue)));
    const auto second = sample();
    Check(
        first.r_ == 2 && first.b_ == 0 && second.r_ == 0 && second.b_ == 2,
        "A same-size HDR image replacement left a stale binding");
    std::cout << "Verified path image views and replacement on " << int(backend) << '\n';
}

/**
 * @brief Exercise nonuniform image selection and compare both storage layouts on one device.
 * @param backend Explicit GPU integrator or CPU reference.
 * @param output Optional per-device JSON lines stream for the offline report.
 * @throws std::runtime_error If the device, active layout or image selection is incorrect.
 */
void CheckImageGrid(TraceBackend backend, std::ostream* output = nullptr) {
    constexpr unsigned kSide  = 16;
    constexpr unsigned kCount = kSide * kSide;
    Scene              scene;
    const auto         panel = std::make_shared<PlaneGeometry>(1, 1);
    for (unsigned i = 0; i < kCount; ++i) {
        ShaderGraph graph;
        const auto  image = std::make_shared<const Texture>(Image{
             {1, 1},
             {static_cast<std::uint8_t>(i), 64, 128, 255}
        });
        const auto mesh = scene.CreateChild<Mesh>(panel, graph.Emission(graph.ImageTexture(image)));
        mesh->position_.Set(float(i % kSide) + 0.5f, float(kSide - i / kSide) - 0.5f, 0);
    }
    OrthographicCamera camera{0, kSide, kSide, 0, 0.1f, 10};
    camera.position_.Set(0, 0, 3);
    auto renderer = Host();
    renderer.SetSize(kSide, kSide);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;
    const auto normal          = renderer.Render(scene, camera);
    Check(bool(normal) && normal.backend_ == backend && normal.device_, normal.error_);
    const unsigned limit = normal.device_->bindless_texture_limit_;
    Check(
        normal.bindless_texture_count_ == (limit >= kCount ? kCount : 0u),
        "Unexpected image table size");
    renderer.options_.allow_bindless_ = false;
    const auto packed                 = renderer.Render(scene, camera);
    Check(
        bool(packed) && packed.backend_ == backend && !packed.bindless_texture_count_,
        "Packed texture override changed the device or retained the image table");
    float maximum{};
    for (unsigned i = 0; i < kCount; ++i) {
        const auto a     = normal.linear_pixels_.at(i);
        const auto b     = packed.linear_pixels_.at(i);
        const auto delta = std::max(
            {std::abs(a.r_ - b.r_),
             std::abs(a.g_ - b.g_),
             std::abs(a.b_ - b.b_),
             std::abs(a.a_ - b.a_)});
        Check(
            delta <= 1.e-6f && std::abs(a.r_ - float(i) / 255.f) <= 1.e-6f &&
                std::abs(a.g_ - 64.f / 255.f) <= 1.e-6f &&
                std::abs(a.b_ - 128.f / 255.f) <= 1.e-6f && a.a_ == 1.f,
            "Nonuniform texture indexing changed an image grid pixel");
        maximum = std::max(maximum, delta);
    }
    if (output) {
        /*
         * Use stable report keys so the saved results survive backend enum changes.
         */
        std::string_view key;
        switch (backend) {
        case TraceBackend::CPU:                key = "CPU"; break;
        case TraceBackend::METAL_COMPUTE:      key = "metal-compute"; break;
        case TraceBackend::METAL_RAY_TRACING:  key = "metal-rt"; break;
        case TraceBackend::VULKAN_COMPUTE:     key = "vulkan-compute"; break;
        case TraceBackend::VULKAN_RAY_TRACING: key = "vulkan-rt"; break;
        case TraceBackend::WEBGPU_COMPUTE:     key = "webgpu"; break;
        case TraceBackend::D3D12_COMPUTE:      key = "dx12-compute"; break;
        case TraceBackend::D3D12_RAY_TRACING:  key = "dx12-rt"; break;
        case TraceBackend::CUDA:               key = "CUDA"; break;
        default:                               throw std::runtime_error("Unknown image grid backend");
        }
        *output << "{\"backend\":\"" << key << "\",\"images\":" << kCount << ",\"limit\":" << limit
                << ",\"indexed\":" << normal.bindless_texture_count_ << ",\"maximum\":" << maximum
                << "}\n";
        output->flush();
        Check(bool(*output), "Failed to save path texture comparison");
    }
    std::cout << "Path image grid " << int(backend) << " indexed " << normal.bindless_texture_count_
              << " limit " << limit << " RGBA max " << maximum << '\n';
}

/**
 * @brief Verify the finite and distant response of a reusable Light Falloff declaration.
 * @throws std::runtime_error For incorrect gains, stale snapshots or redundant texture bakes.
 */
void CheckFalloffBindings() {
    ShaderGraph graph;
    const auto  power    = graph.LightFalloff();
    const auto  full     = graph.Emission({1, 1, 1}, graph.Output(power, "constant"));
    const auto& response = *full.Standard()->view_response_;
    const auto  distant  = response.Evaluate(
        Detail::ViewResponse::EMISSION,
        {0, 0, 1},
        {0, 0, 1},
        true,
        std::numeric_limits<float>::max());
    Check(
        distant.x == 100.f && full.ForwardGraph()->Standard()->emissive_intensity_ == 100.f,
        "Falloff defaults or distant light sentinel changed");
    Reject([&] { (void)graph.Bake(power.first, power.second, {4, 4}); });
    Reject([&] { (void)graph.Output(power, "distance"); });

    /*
     * A single packed response can drive each independent surface channel.
     * The smooth branch must stay finite at zero length.
     */
    graph.Set(power, "strength", 0.25f);
    graph.Set(power, "smooth", 4.f);
    const auto  paired = graph.Principled({1, 1, 1}, power, graph.Output(power, "linear"));
    const auto& pair   = *paired.Standard()->view_response_;
    const auto  a = pair.Evaluate(Detail::ViewResponse::ROUGHNESS, {0, 0, 1}, {0, 0, 1}, true, 2.f);
    const auto  b = pair.Evaluate(Detail::ViewResponse::METALNESS, {0, 0, 1}, {0, 0, 1}, true, 2.f);
    const auto  zero =
        pair.Evaluate(Detail::ViewResponse::ROUGHNESS, {0, 0, 1}, {0, 0, 1}, true, 0.f);
    Check(a.x == 0.125f && b.x == 0.25f && zero.x == 0, "Incorrect falloff socket reuse");

    /*
     * UV strength is independent of both distance and smoothing. It should
     * survive republishing in both execution modes with one shared allocation.
     */
    graph.SetBakeSize({16, 16});
    const auto  varying  = graph.LightFalloff(graph.Noise(3.f), 0.5f);
    const auto  material = graph.Emission({1, 0.5f, 0}, graph.Output(varying, "linear"));
    const auto& texture  = material.Standard()->emissive_map_;
    graph.Set(varying, "smooth", 2.f);
    const auto next = graph.Compile();
    Check(
        texture && texture == material.ForwardGraph()->Standard()->emissive_map_ &&
            texture == next.Standard()->emissive_map_ &&
            texture == next.ForwardGraph()->Standard()->emissive_map_,
        "Falloff smoothing rebuilt the radiance texture");
    const auto combined = graph.Emission(graph.Fresnel(), power);
    Check(
        combined.Standard()->view_response_->HasPrograms(),
        "Emission dropped one of its two dynamic inputs");

    /*
     * Long chains need one lane. Reject excess rows before uploading the stream.
     */
    auto chain = power;
    for (unsigned i = 1; i < Detail::ShaderProgram::kLimit; ++i) {
        chain = graph.Math("ADD", chain, 1.f);
    }
    const auto limit = graph.Emission({1, 1, 1}, chain);
    Check(
        limit.Standard()->view_response_->TraceRows() ==
            3 * Detail::ViewResponse::COUNT + Detail::ShaderProgram::kLimit,
        "Material compiler dropped live instructions");
    Reject([&] { (void)graph.Emission({1, 1, 1}, graph.Math("ADD", chain, 1.f)); });
}

/**
 * @brief Check both directions of MIS against analytic triangle densities.
 * @throws std::runtime_error For biased spherical samples or inconsistent PDFs.
 */
void CheckProjectedEmitter() {
    /*
     * Reuse a real material draw, then constrain the sampled distribution
     * to one triangle whose spherical projection is the positive octant.
     */
    Scene       scene;
    ShaderGraph graph;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), graph.Emission({1, 1, 1}));
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 4);
    auto renderer = Host();
    renderer.SetSize(4, 4);
    auto capture = Detail::CaptureTraceScene(scene, camera, renderer.options_);
    Detail::PrepareTraceGeometry(capture, {});
    Check(!capture.faces_.empty(), "Missing emitter geometry");
    capture.faces_.resize(1);
    capture.primitives_.resize(1);
    auto& positions = capture.primitives_.front().positions_;
    positions       = {
        glm::vec4{1, 0, 0, 1},
        glm::vec4{0, 1, 0, 1},
        glm::vec4{0, 0, 1, 1}
    };
    const auto normal              = glm::normalize(glm::vec3{1});
    capture.faces_.front().normal_ = normal;
    const Detail::TraceEmitters lights{capture, {}};
    Check(lights.Available(), "Empty analytic light");

    /*
     * Equal-area samples on an octant have mean direction (1/2,1/2,1/2).
     * Check each barycentric coordinate against the corresponding ray hit.
     */
    constexpr unsigned kGrid = 64;
    glm::dvec3         total{};
    for (unsigned i = 0; i < kGrid * kGrid; ++i) {
        const glm::vec3 variates{
            0.5f, (float(i % kGrid) + 0.5f) / kGrid, (float(i / kGrid) + 0.5f) / kGrid};
        glm::vec3  direction{};
        float      pdf{};
        const auto hit   = lights.Sample(capture, {}, variates, direction, pdf);
        const auto point = direction * hit.distance_;
        Check(
            hit.triangle_ == 0 && std::abs(pdf - 2.f / std::numbers::pi_v<float>) < 1.e-6f &&
                std::abs(pdf - lights.Pdf(capture, hit, {}, direction)) < 1.e-6f &&
                std::abs(point.y - hit.u_) < 1.e-6f && std::abs(point.z - hit.v_) < 1.e-6f &&
                point.x >= 0 && point.y >= 0 && point.z >= 0,
            "Inconsistent solid angle density or barycentrics");
        total += direction;
    }
    Check(
        glm::length(total / double(kGrid * kGrid) - glm::dvec3{0.5}) < 0.0003,
        "Projected light density is not uniform");

    /*
     * Beyond the longest edge, area sampling uses the squared distance
     * divided by projected area. Verify it from both sides of the emitter.
     */
    for (const float side : {-1.f, 1.f}) {
        const auto  origin = normal * (5.f * side);
        float       pdf{};
        glm::vec3   direction{};
        const auto  hit = lights.Sample(capture, origin, {0.2f, 0.69f, 0.33f}, direction, pdf);
        const float reference = hit.distance_ * hit.distance_ /
                                (0.5f * std::sqrt(3.f) * std::abs(glm::dot(direction, normal)));
        Check(
            hit.triangle_ == 0 && std::abs(pdf - reference) < 1.e-5f &&
                std::abs(pdf - lights.Pdf(capture, hit, origin, direction)) < 1.e-5f,
            "Inconsistent area density");
    }
}

/**
 * @brief Expose the unmodified smooth normal through a lobe with a tilted normal map.
 * @return Immutable mapped BSDF with a geometry-dependent emission channel.
 * @throws std::runtime_error If the normal texture or emission program was discarded.
 */
static MeshMaterial MappedGeometry() {
    ShaderGraph graph;
    const auto  texel = graph.ImageTexture(std::make_shared<Texture>(
        Image{
             {1, 1},
             {206, 160, 214, 255}
    },
        TextureColorSpace::LINEAR));
    const auto  root  = graph.PrincipledNode({0, 0, 0}, 0.5f, 0.f, graph.NormalMap(texel));
    graph.Connect(graph.Geometry().normal_, root, "emissionColor");
    graph.Set(root, "emissionStrength", 1.f);
    auto        material = graph.Compile(root);
    const auto* surface  = material.Standard();
    Check(
        surface && surface->normal_map_ && surface->view_response_,
        "Lost map or geometry response on a single lobe");
    return material;
}

/**
 * @brief Verify independent mesh field requests, version lifetime and cancellation.
 * @throws std::runtime_error If topology is stale or depends on reader order.
 */
void CheckTopologyVersions() {
    const auto mesh = std::make_shared<Geometry>(
        std::vector<Vertex>{
            {{-1, 1, 0}},
            {{0, 1, 1}},
            {{-1, -1, 0}},
            {{0, -1, 1}},
            {{0, 1, 1}},
            {{1, 1, 0}},
            {{0, -1, 1}},
            {{1, -1, 0}}},
        std::vector<std::uint32_t>{0, 2, 1, 1, 2, 3, 4, 6, 5, 5, 6, 7});
    const auto original = Geometry::Snapshot(mesh);
    using Samples       = std::array<glm::vec2, 8>;
    const auto read     = [](const Geometry& geometry, unsigned fields) {
        Samples data{};
        Detail::MeshTopology::Resolve(geometry, fields, data, {});
        return data;
    };
    constexpr auto  curvature = Detail::kPointinessField;
    constexpr auto  island    = Detail::kIslandField;
    TraceStopSource cancelled;
    cancelled.request_stop();
    Samples unused;
    unused.fill(glm::vec2{-1});
    Detail::MeshTopology::Resolve(*original, curvature | island, unused, cancelled.get_token());
    Check(unused.front() == glm::vec2{-1}, "Cancelled topology touched the destination");
    auto       job = std::async(std::launch::async, [&] { return read(*original, curvature); });
    const auto components = read(*original, island);
    const auto folded     = job.get();
    const auto joint      = read(*original, island | curvature);
    Check(
        read(*original, island) == components && read(*original, curvature) == folded,
        "Mesh fields depended on the previous reader");
    for (unsigned i = 0; i < joint.size(); ++i) {
        Check(
            components[i].x == 0 && folded[i].y == 0 && joint[i] == components[i] + folded[i],
            "Independent mesh fields changed each other");
        Check(joint[i].y == joint[i < 4 ? 0 : 4].y, "Island color varied within a panel");
    }
    Check(
        joint[0].y != joint[4].y && joint[1].x == joint[4].x && joint[3].x == joint[6].x &&
            joint[1].x > 0.5f,
        "Fold did not preserve split connectivity and welded curvature");
    std::array<Vec3, 8> flat;
    for (unsigned i = 0; i < flat.size(); ++i) {
        flat[i]    = original->Vertices()[i].position_;
        flat[i].z_ = 0;
    }
    mesh->SetPositions(flat);
    Check(read(*mesh, curvature)[1].x == 0.5f, "Position edit did not invalidate curvature");
    mesh->SetIndices(std::array<std::uint32_t, 12>{0, 2, 1, 1, 2, 3, 1, 3, 5, 5, 3, 7});
    const auto joined = read(*mesh, island);
    Check(
        joined[0].y == joined[7].y && read(*original, island | curvature) == joint,
        "Connectivity edit reused or mutated an earlier snapshot");
}

/**
 * @brief Create a triangle with asymmetric bounds and nonsequential corners.
 * @return Indexed mesh with its first corner at (-2, -2) and center at (2, 2).
 */
std::shared_ptr<Geometry> AttributeTriangle() {
    constexpr Vec3 normal{0, 0, 1};
    return std::make_shared<Geometry>(
        std::vector<Vertex>{
            {{-2, -2, 0}, {}, normal},
            { {-2, 6, 0}, {}, normal},
            { {6, -2, 0}, {}, normal}
    },
        std::vector<std::uint32_t>{0, 2, 1});
}

/**
 * @brief Build a sloped mesh whose local Z crosses the radial X axis.
 * @return An eight-unit plane with a one-unit morph along Z.
 */
std::shared_ptr<Geometry> RadialMorphPlane() {
    auto plane = std::make_shared<PlaneGeometry>(8, 8);
    for (auto& vertex : plane->EditVertices()) {
        vertex.position_.z_ = vertex.position_.x_ * 0.25f;
    }
    plane->MarkNeedsUpdate();
    MorphTarget lift;
    lift.relative_ = true;
    lift.positions_.assign(4, Vec3{0, 0, 1});
    return plane->WithMorphTargets(std::span{&lift, 1});
}

/**
 * @brief Encode a signed radial X direction in the emission channels.
 * @return A graph with a green step at the original mesh center.
 */
MeshMaterial RadialMorphMaterial() {
    ShaderGraph graph;
    return graph.Emission(
        graph.VectorMath("MULTIPLY_ADD", graph.Tangent("X"), glm::vec3{0.375f}, glm::vec3{0.5f}));
}

/**
 * @brief Resolve the same Light Path graph before, between and behind interfaces.
 * @param backend Required integrator, without automatic fallback.
 * @param executable Optional Blender executable for independent pixel comparisons.
 * @throws std::runtime_error For an invalid path classification or segment length.
 */
void CheckLightPath(TraceBackend backend, const std::filesystem::path& executable = {}) {
    /*
     * Encode independent flags in red and counters in green. No primary ray
     * can accidentally reproduce either a transmitted or a transparent hit.
     */
    ShaderGraph graph;
    const auto  path   = graph.LightPath();
    const auto  socket = [&](std::string_view name) { return graph.Output(path, name); };
    const auto  add    = [&](ShaderLink total, std::string_view name, float weight) {
        return graph.Math("MULTIPLY_ADD", socket(name), weight, total);
    };
    auto flags        = add(path, "isGlossyRay", 2.f);
    flags             = add(flags, "isSingularRay", 4.f);
    flags             = add(flags, "isTransmissionRay", 8.f);
    flags             = add(flags, "isReflectionRay", 16.f);
    flags             = add(flags, "isDiffuseRay", 32.f);
    auto depth        = add(socket("rayDepth"), "transmissionDepth", 4.f);
    depth             = add(depth, "transparentDepth", 16.f);
    depth             = add(depth, "glossyDepth", 64.f);
    depth             = add(depth, "diffuseDepth", 256.f);
    const auto output = graph.Rgb(flags, depth, socket("rayLength"));
    Reject([&] { (void)graph.Bake(output.first, output.second); });
    Reject([&] { (void)socket("glossDepth"); });

    /*
     * Keep the geometry identical for the native renderer and the reference.
     * Offset the diagonals so a fixed sample cannot land on a shared edge.
     */
    Scene      scene;
    const auto plane = std::make_shared<PlaneGeometry>(8, 8);
    const auto panel = scene.CreateChild<Mesh>(plane, graph.Emission(output));
    panel->position_.Set(0.09375f, 0, 0);
    OrthographicCamera camera{-1, 1, 1, -1, 0.25f, 20};
    camera.position_.Set(0, 0, 4.25f);
    auto renderer = Host();
    renderer.SetSize(16, 16);
    renderer.SetSampling(2, 2);
    renderer.options_.backend_ = backend;
    const auto verify = [&](const Camera& lens, std::string_view label, glm::vec3 expected) {
        const auto frame = renderer.Render(scene, lens);
        Check(bool(frame), frame.error_);
        Check(
            frame.backend_ == backend && frame.gpu_integration_ == (backend != TraceBackend::CPU),
            "Light Path used an unexpected device");
        if (!executable.empty()) {
            CheckReferenceFrame(
                frame, Detail::RenderCycles(scene, lens, renderer.options_, executable), label);
        }
        const auto first = frame.linear_pixels_.front();
        std::cout << label << " RGB " << first.r_ << " " << first.g_ << " " << first.b_ << '\n';
        for (const auto pixel : frame.linear_pixels_) {
            Check(
                std::abs(pixel.r_ - expected.x) < 1.e-4f &&
                    std::abs(pixel.g_ - expected.y) < 1.e-4f &&
                    std::abs(pixel.b_ - expected.z) < 1.e-4f && pixel.a_ == 1.f,
                label);
        }
    };
    if (backend == TraceBackend::CPU) {
        CheckTopologyVersions();
    }
    verify(camera, "Light Path camera", {1, 0, 4});
    panel->SetMaterial(MappedGeometry());
    verify(camera, "Geometry before normal mapping", {0, 0, 1});
    {
        ShaderGraph source;
        const auto  active  = source.VertexColor();
        const auto  chosen  = source.VertexColor("Paint");
        const auto  absent  = source.VertexColor("Mask");
        const auto  rgb     = source.SplitRgb(chosen.color_);
        const auto  program = source.Emission(source.Rgb(rgb[0], active.alpha_, absent.alpha_));
        const auto  painted = std::make_shared<PlaneGeometry>(8, 8);
        std::array<Color, 4> colors;
        colors.fill({0.25f, 0.625f, 0.875f, 0.375f});
        painted->SetColors(colors, "Paint");
        const auto first = Geometry::Snapshot(painted);
        Reject([&] { (void)source.Bake(chosen.color_.first, chosen.color_.second); });
        Reject([&] { (void)source.VertexColor(std::string{"A\0B", 3}); });
        Reject([&] { painted->SetColors(std::span{colors}.first(3)); });
        Reject([&] { painted->SetColors(colors, std::string{"A\0B", 3}); });
        colors[0].a_ = std::numeric_limits<float>::infinity();
        Reject([&] { painted->SetColors(colors); });
        Check(Geometry::Snapshot(painted) == first, "Invalid color edit changed the mesh revision");
        panel->SetGeometry(painted);
        panel->SetMaterial(program);
        verify(camera, "Vertex Color named stream", {0.25f, 0.375f, 0});
        colors.fill({0.8125f, 0.625f, 0.375f, 0.75f});
        painted->SetColors(colors, "Mask");
        verify(camera, "Vertex Color stream swap", {0, 0.75f, 0.75f});
        source.SetProperty(chosen.color_.first, "layerName", std::string{"Mask"});
        panel->SetMaterial(source.Compile());
        verify(camera, "Vertex Color node edit", {0.8125f, 0.75f, 0.75f});
        painted->SetColors({});
        verify(camera, "Vertex Color missing stream", {0, 0, 0});
        panel->SetGeometry(first);
        panel->SetMaterial(program);
        verify(camera, "Vertex Color replay", {0.25f, 0.375f, 0});
        std::array<MorphTarget, 2> targets;
        targets[0].relative_ = false;
        targets[0].colors_.assign(4, Color{0.5f, 0.125f, 0.75f, 0.25f});
        targets[1].relative_ = true;
        targets[1].colors_.assign(4, Color{-0.125f, 0, 0, 0.125f});
        const auto morph = first->WithMorphTargets(targets);
        Check(morph->ColorLayerName() == "Paint", "Morph attachment lost the color layer");
        morph->SetColors(colors, "Paint");
        Reject([&] { morph->SetColors({}); });
        panel->SetGeometry(morph);
        panel->SetMorphWeight(0, 1);
        verify(camera, "Vertex Color absolute morph", {0.5f, 0.25f, 0});
        panel->SetMorphWeight(0, 0);
        panel->SetMorphWeight(1, 1);
        verify(camera, "Vertex Color relative morph", {0.6875f, 0.875f, 0});
        panel->SetGeometry(plane);
    }
    /*
     * An orthographic crop on the left of the original center has a
     * positive Y tangent. Using the deformed Z would reverse every pixel.
     * The reference packet stores evaluated vertices only.
     */
    if (executable.empty()) {
        panel->position_.Set(2, 0, 0);
        panel->SetGeometry(RadialMorphPlane());
        panel->SetMaterial(RadialMorphMaterial());
        verify(camera, "Tangent original positions", {0.5f, 0.875f, 0.5f});
        panel->SetMorphWeight(0, 1);
        verify(camera, "Tangent relative morph", {0.5f, 0.875f, 0.5f});
        panel->SetGeometry(plane);
    }
    /*
     * This triangle covers the camera footprint strictly inside its edges.
     * Reconstruct the known XY origin from barycentrics and separately
     * reconstruct the bounds center from the oriented unit tangent. Each
     * identity holds at every subpixel, independent of the path sampler.
     */
    {
        panel->position_.Set(0, 0, 0);
        panel->SetGeometry(AttributeTriangle());
        ShaderGraph attributes;
        const auto  hit     = attributes.Geometry();
        const auto  pos     = attributes.SplitXyz(hit.position_);
        const auto  uv      = attributes.SplitXyz(hit.parametric_);
        const auto  tangent = attributes.SplitXyz(hit.tangent_);
        const auto  add     = [&](auto a, auto b) { return attributes.Math("ADD", a, b); };
        const auto  sub     = [&](auto a, auto b) { return attributes.Math("SUBTRACT", a, b); };
        const auto  mul     = [&](auto a, auto b) { return attributes.Multiply(a, b); };
        const auto  third   = sub(1.f, add(uv[0], uv[1]));
        const auto  origin  = attributes.Rgb(
            sub(mul(uv[1], 8.f), pos[0]),
            sub(mul(third, 8.f), pos[1]),
            add(mul(uv[0], 8.f), add(pos[0], pos[1])));
        panel->SetMaterial(attributes.Emission(origin));
        verify(camera, "Geometry corner identities", {2, 2, 4});
        const auto x      = sub(pos[0], 2.f);
        const auto y      = sub(pos[1], 2.f);
        const auto radius = attributes.Math("SQRT", add(mul(x, x), mul(y, y)));
        const auto center = attributes.Rgb(
            add(mul(tangent[0], radius), pos[1]),
            sub(pos[0], mul(tangent[1], radius)),
            add(tangent[2], hit.pointiness_));
        panel->SetMaterial(attributes.Emission(center));
        verify(camera, "Geometry tangent identities", {2, 2, 0.5f});
        panel->SetMaterial(
            attributes.Emission(attributes.Rgb(hit.random_per_island_, hit.pointiness_, uv[2])));
        verify(camera, "Geometry topology attributes", {0.582423f, 0.5f, 0});
        panel->SetGeometry(plane);
        panel->position_.Set(0.09375f, 0, 0);
    }
    const auto [direction, axial, radial] = graph.CameraData();
    const auto forward                    = graph.SplitXyz(direction)[2];
    const auto projected                  = graph.Multiply(forward, radial);
    Reject([&] { (void)graph.Bake(direction.first, direction.second); });
    panel->SetMaterial(graph.Emission(graph.Rgb(axial, projected, socket("rayLength"))));
    verify(camera, "Camera Data near clip", {4.25f, 4.25f, 4.f});
    /*
     * Rotate the scene onto the X axis. Multiplying the clipped part of
     * each oblique ray by its forward cosine recovers the near plane.
     */
    PerspectiveCamera oblique{50.f, 1.f, 0.25f, 20};
    oblique.position_.Set(4.25f, 0, 0);
    oblique.LookAt(0, 0, 0);
    panel->position_.Set(0, 0, 0.09375f);
    panel->rotation_.Set(0, 0.5f * std::numbers::pi_v<float>, 0);
    const auto clipped = graph.Math("SUBTRACT", radial, socket("rayLength"));
    panel->SetMaterial(
        graph.Emission(graph.Rgb(axial, projected, graph.Multiply(forward, clipped))));
    verify(oblique, "Camera Data perspective", {4.25f, 4.25f, 0.25f});
    panel->rotation_.Set(0, 0, 0);
    panel->position_.Set(0.09375f, 0, 0);
    panel->SetMaterial(graph.Emission(output));
    const auto clear = graph.Compile(graph.Add(NodeKind::TRANSPARENT));
    const auto pane  = scene.CreateChild<Mesh>(plane, clear);
    pane->position_.Set(0.03125f, 0, 2);
    verify(camera, "Light Path transparent", {1, 16, 4});

    /*
     * Matched indices make refraction deterministic. A transmission is
     * glossy and singular, but advances only transmission and total depth.
     */
    const auto glass = graph.Compile(graph.Add(
        NodeKind::GLASS,
        {
            {       "color", Color{1, 1, 1}},
            {         "ior",            1.f},
            {   "roughness",            0.f},
            {"distribution",          "GGX"}
    }));
    pane->SetMaterial(glass);
    verify(camera, "Light Path transmission", {14, 5, 2});
    /*
     * A delta transmission uses the authored tint without a Fresnel term.
     * At normal incidence the second hit is independent of the chosen IOR.
     */
    pane->SetMaterial(graph.Refraction({0.5f, 0.25f, 0.75f}, 0.f, 1.65f));
    verify(camera, "Light Path refraction", {7.f, 1.25f, 1.5f});
    pane->SetMaterial(glass);
    panel->SetMaterial(graph.Emission(graph.Rgb(axial, projected, socket("rayLength"))));
    verify(camera, "Camera Data transmission", {4.25f, 4.25f, 2.f});
    const auto hit       = graph.Geometry();
    const auto worldZ    = graph.SplitXyz(hit.position_)[2];
    const auto surfaceZ  = graph.SplitXyz(hit.normal_)[2];
    const auto faceZ     = graph.SplitXyz(hit.true_normal_)[2];
    const auto incomingZ = graph.SplitXyz(hit.incoming_)[2];
    Reject([&] { (void)graph.Bake(hit.position_.first, hit.position_.second); });
    panel->position_.Set(0.09375f, 0, 0.625f);
    panel->rotation_.Set(0, std::numbers::pi_v<float>, 0);
    panel->SetMaterial(graph.Emission(graph.Rgb(worldZ, incomingZ, faceZ), hit.backfacing_));
    verify(camera, "Geometry transmitted back face", {0.625f, 1, 1});
    panel->position_.Set(0.09375f, 0, 0);
    panel->rotation_.Set(0, 0, 0);
    panel->SetMaterial(graph.Emission(output));
    const auto front = scene.CreateChild<Mesh>(plane, glass);
    front->position_.Set(-0.03125f, 0, 3);
    verify(camera, "Light Path double transmission", {14, 10, 2});
    pane->SetMaterial(clear);
    verify(camera, "Light Path transmitted through alpha", {14, 21, 3});

    /*
     * Share an emission branch across both sides of a nested shader mix.
     * This requires reusing its virtual RGB sources before the final return.
     */
    front->visible_       = false;
    const auto base       = graph.EmissionNode(graph.Rgb(path, socket("rayDepth"), 0.25f), 0.5f);
    const auto reflection = graph.EmissionNode({0, 0.25f, 1}, socket("isTransmissionRay"));
    const auto cameraTint = graph.EmissionNode({1, 0, 0}, graph.Multiply(path, 0.125f));
    const auto select     = graph.MixShader(
        graph.AddShader(base, reflection),
        graph.AddShader(base, cameraTint),
        graph.Multiply(path, 2.f));
    panel->SetMaterial(graph.Compile(select));
    verify(camera, "Light Path layered camera", {0.625f, 0, 0.125f});
    pane->SetMaterial(glass);
    verify(camera, "Light Path layered transmission", {0, 0.75f, 1.125f});

    /*
     * Both branches read the same checker with different strengths. At
     * camera incidence the sum of weights is 0.75. Align its two seams
     * with pixel boundaries so even a single inverted UV fails the test.
     */
    pane->visible_ = false;
    panel->position_.Set(0, 0, 0);
    const auto uv      = graph.Uv();
    const auto checker = graph.Checker({1, 0, 0}, {0, 0, 1}, 2.f);
    graph.Connect(uv.first, uv.second, checker.first, "vector");
    const auto dim    = graph.EmissionNode(checker, 0.25f);
    const auto bright = graph.EmissionNode(checker, path);
    const auto layer  = graph.MixShader(dim, graph.AddShader(dim, bright), 0.5f);
    const auto mapped = graph.Compile(layer);
    Check(
        mapped.Standard() && mapped.Standard()->emissive_map_ && mapped.Standard()->view_response_,
        "Shader layers lost the shared texture or the ray-dependent gain");
    panel->SetMaterial(mapped);
    const auto pattern = renderer.Render(scene, camera);
    Check(bool(pattern), pattern.error_);
    Check(
        pattern.backend_ == backend && pattern.gpu_integration_ == (backend != TraceBackend::CPU),
        "Textured shader layers used an unexpected device");
    if (!executable.empty()) {
        CheckReferenceFrame(
            pattern,
            Detail::RenderCycles(scene, camera, renderer.options_, executable),
            "Light Path textured layers");
    }
    /*
     * Plane UVs grow downwards. Color A covers opposite row and column parity.
     */
    Check(pattern.linear_pixels_.size() == 256, "Unexpected checker extent");
    for (unsigned i = 0; i < 256; ++i) {
        const bool red   = (i % 16 < 8) != (i / 16 < 8);
        const auto pixel = pattern.linear_pixels_[i];
        Check(
            pixel.r_ == (red ? 0.75f : 0.f) && pixel.b_ == (red ? 0.f : 0.75f) && pixel.g_ == 0 &&
                pixel.a_ == 1,
            "Shared checker or per-branch strength lost in nested shader mix");
    }
    panel->position_.Set(0.09375f, 0, 0);
    const auto transparent = graph.Add(NodeKind::TRANSPARENT);
    const auto covered     = graph.Compile(graph.MixShader(transparent, layer, 0.25f));
    Check(
        covered.opacity_ == 0.25f && covered.Standard()->emissive_map_ &&
            covered.Standard()->view_response_,
        "Constant coverage discarded the visible branch program");

    /*
     * Place an emitter behind the lens. Reflection and its selected lobe
     * should agree per path even when the two renderers use independent
     * random directions. Direct light samples have no sampled lobe yet.
     */
    const auto ceiling = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(40, 40), clear);
    ceiling->position_.Set(0.03125f, 0, 6);
    renderer.SetSampling(32, 1);
    const auto compareChannels = [&](std::string_view label, const TraceResult& frame) {
        Check(bool(frame), frame.error_);
        float sum = 0;
        for (const auto pixel : frame.linear_pixels_) {
            Check(
                std::abs(pixel.r_ - pixel.g_) < 1.e-4f && std::abs(pixel.r_ - pixel.b_) < 1.e-4f,
                label);
            sum += pixel.r_;
        }
        Check(sum > 0, "Missing reflected radiance");
        const float mean = sum / frame.linear_pixels_.size();
        std::cout << label << " mean " << mean << '\n';
        return mean;
    };
    const auto reflect = [&](std::string_view label, ShaderLink rgb) {
        ceiling->SetMaterial(graph.Emission(rgb));
        const auto frame = renderer.Render(scene, camera);
        Check(
            frame.backend_ == backend && frame.gpu_integration_ == (backend != TraceBackend::CPU),
            "Reflection probe used an unexpected device");
        const float mean = compareChannels(label, frame);
        if (!executable.empty()) {
            /*
             * Independent 32-sample sequences do not share random directions.
             * Keep per-pixel channel equality above and bound integrated energy
             * separately over the 8192 paths in each frame.
             */
            const float reference = compareChannels(
                label, Detail::RenderCycles(scene, camera, renderer.options_, executable));
            Check(std::abs(mean - reference) < 0.01f, "Light Path radiance differs from Cycles");
        } else if (backend != TraceBackend::CPU) {
            auto cpu = Host();
            cpu.SetSize(16, 16);
            cpu.SetSampling(32, 1);
            const auto host = cpu.Render(scene, camera);
            Check(bool(host), host.error_);
            Check(
                std::abs(mean - compareChannels(label, host)) < 0.001f,
                "Light Path device energy differs from CPU");
        }
    };
    const auto white = graph.DiffuseNode({1, 1, 1});
    const auto blue  = graph.DiffuseNode({0, 0, 1});
    panel->SetMaterial(graph.Compile(graph.MixShader(blue, white, path)));
    reflect(
        "Light Path diffuse reflection",
        graph.Rgb(socket("isReflectionRay"), socket("isDiffuseRay"), socket("diffuseDepth")));
    panel->SetMaterial(graph.Glossy({1, 1, 1}, 0.3f));
    reflect(
        "Light Path glossy reflection",
        graph.Rgb(socket("isReflectionRay"), socket("isGlossyRay"), socket("glossyDepth")));
    panel->SetMaterial(graph.Diffuse({1, 1, 1}));
    const auto direct = graph.Math("SUBTRACT", 1.f, socket("isReflectionRay"));
    reflect(
        "Light Path direct emitter",
        graph.Rgb(
            direct,
            graph.Math("SUBTRACT", socket("rayDepth"), socket("diffuseDepth")),
            graph.Math("SUBTRACT", direct, path)));

    /*
     * Hits and direct samples on the ceiling are 1.75 units behind the
     * eye. A local ray length or unsigned depth fails this identity.
     */
    reflect(
        "Camera Data behind lens",
        graph.Rgb(1.75f, graph.Multiply(axial, -1.f), graph.Multiply(projected, -1.f)));
    /*
     * The back of the emitter is six units above the receiver. Both
     * direct samples and continuation hits must see the oriented normal,
     * the direction to the previous vertex and the actual sampled point.
     */
    reflect(
        "Geometry emitter frame",
        graph.Rgb(hit.backfacing_, graph.Multiply(surfaceZ, -1.f), graph.Multiply(faceZ, -1.f)));
    reflect(
        "Geometry incoming segment",
        graph.Rgb(
            1.f,
            graph.Multiply(worldZ, 1.f / 6.f),
            graph.Multiply(graph.Multiply(incomingZ, socket("rayLength")), -1.f / 6.f)));
    std::cout << "Light Path hits " << int(backend) << " verified" << '\n';
}

/**
 * @brief Build, edit and replace nested definitions after the device has drawn a flat graph.
 * @tparam DrawFrame Callback accepting a material and returning an RGB pixel.
 * @tparam BuildCount Callback reading the native PSO counter.
 * @param render Draw one immutable publication.
 * @param builds Count resident pipeline builds or return zero for path integration.
 * @throws std::runtime_error For stale values, incorrect flattening or PSO churn.
 */
template <typename DrawFrame, typename BuildCount>
void CheckGroupEdits(DrawFrame render, BuildCount builds) {
    ShaderGraph graph;
    const Color tint{0.82f, 0.21f, 0.06f};
    const auto  ray      = graph.LightPath();
    const auto  baseline = render(graph.Emission(tint, graph.Multiply(ray, 0.25f)));
    const auto  warmed   = builds();

    /*
     * Two levels of indirection around the same instructions must reuse the
     * flat pipeline even when a replacement comes from a different pool.
     */
    const auto layer = [&](float gain) {
        auto       definition = std::make_shared<ShaderGraph>();
        const auto energy     = definition->Parameter("gain", gain);
        definition->SetSurface(
            definition->EmissionNode(tint, definition->Multiply(definition->LightPath(), energy)));
        return definition;
    };
    auto       first   = layer(0.25f);
    auto       second  = layer(0.75f);
    auto       wrapper = std::make_shared<ShaderGraph>();
    const auto inner   = wrapper->Group(first);
    wrapper->SetSurface(inner);
    const auto node     = graph.Group(wrapper);
    const auto original = graph.Compile(node);
    Check(render(original) == baseline, "Group expansion changed the equivalent flat graph");
    auto lastRed = baseline.r;
    for (unsigned edit = 0; edit < 8; ++edit) {
        wrapper->SetGroup(inner, edit % 2 == 0 ? second : first);
        wrapper->Set(inner, "gain", 0.35f + 0.075f * edit);
        const auto current = graph.Compile();
        const auto pixel   = render(current);
        Check(pixel.r > lastRed && pixel.r > pixel.g, "Group edit missed the rendered frame");
        lastRed = pixel.r;
        Check(
            render(original) == baseline && render(current) == pixel,
            "Group snapshot changed after a shared edit");
    }
    wrapper->SetGroup(inner, second);
    const auto previous = render(graph.Compile());
    second->SetSurface(
        second->EmissionNode({0.06f, 0.21f, 0.82f}, second->Multiply(second->LightPath(), 0.875f)));
    const auto replaced = render(graph.Compile());
    Check(
        previous.r > previous.b && replaced.b > replaced.r && render(original) == baseline,
        "Child topology change did not propagate through two instances");
    Check(builds() == warmed, "Group boundaries or overrides changed the flat pipeline");
}

/**
 * @brief Exercise interface boundaries, lifetime and per-instance texture invalidation.
 * @throws std::runtime_error If an invalid edit succeeds or a publication retains stale state.
 */
void CheckGroupState() {
    auto       body    = std::make_shared<ShaderGraph>();
    const auto amount  = body->Parameter("amount", 0.25f);
    const auto ignored = body->Parameter("unrelated", 0.125f);
    body->Expose("alpha", amount);
    body->Expose("unused", ignored);
    body->SetSurface(body->DiffuseNode(body->Rgb(amount, 0.f, 0.f)));
    Reject([&] { (void)body->Parameter("amount", 1.f); });
    Reject([&] { (void)body->Parameter("", 0.f); });
    Reject([&] { (void)body->Parameter("bad", std::numeric_limits<float>::infinity()); });
    Reject([&] { (void)body->Group(body); });
    auto       middle = std::make_shared<ShaderGraph>();
    const auto nested = middle->Group(body);
    middle->SetSurface(nested);
    Reject([&] { (void)body->Group(middle); });
    ShaderGraph graph;
    const auto  call = graph.Group(middle);
    const auto  red  = graph.Compile(call);
    Check(red.color_.r_ == 0.25f, "Lost parameter default");
    body->SetOutput(ignored.first, "value", 0.35f);
    Check(
        graph.Compile().shader_program_ == red.shader_program_,
        "An unused output invalidated a group publication");
    body->SetOutput(amount.first, "value", 0.5f);
    const auto updated = graph.Compile();
    Check(updated.color_.r_ == 0.5f && red.color_.r_ == 0.25f, "Lost nested default edit");
    middle->Set(nested, "amount", 0.75f);
    const auto overridden = graph.Compile();
    Check(overridden.color_.r_ == 0.75f, "Instance ignored a typed override");
    Reject([&] { graph.SetGroup(call, std::make_shared<ShaderGraph>()); });
    Reject([&] { middle->Set(nested, "amount", Color{}); });
    Reject([&] { middle->Connect(nested, "alpha", nested, "amount"); });
    Reject([&] {
        (void)graph.Group(
            body,
            {
                {"bad", 1.f}
        });
    });
    Reject([&] {
        (void)graph.Group(
            body,
            {
                {"amount",  1.f},
                {"amount", 0.5f}
        });
    });
    Check(
        graph.Compile().shader_program_ == overridden.shader_program_,
        "Rejected edit changed group state");

    /*
     * Exposing a second closure must not change the conventional surface.
     * Explicitly switching back selects the original result on the same node.
     */
    ShaderGraph host;
    const auto  instance = host.Group(body);
    const auto  normal   = host.Compile(instance);
    host.Set(instance, "unrelated", 0.9f);
    Check(
        host.Compile().shader_program_ == normal.shader_program_,
        "Editing a dormant instance parameter discarded the material");
    body->Expose("other", body->Output(body->DiffuseNode(body->Rgb(ignored, 0.f, 0.f)), "surface"));
    host.Connect(instance, "other", host.Output(), "surface");
    Check(
        host.Compile().color_.r_ == 0.9f && host.Compile(instance).color_.r_ == 0.5f,
        "Selecting another group surface did not change the binding");

    /*
     * Removing and redeclaring a socket in a shared definition must never
     * reinterpret previously installed values or send closures into math.
     */
    auto       dynamic = std::make_shared<ShaderGraph>();
    const auto scalar  = dynamic->Parameter("paint", 0.3f);
    dynamic->SetSurface(dynamic->DiffuseNode(scalar));
    const auto brush = host.Group(
        dynamic,
        {
            {"paint", 0.7f}
    });
    const auto before = host.Compile(brush);
    dynamic->Remove(scalar.first);
    const auto color = dynamic->Parameter("paint", Color{});
    dynamic->SetSurface(dynamic->DiffuseNode(color));
    Reject([&] { (void)host.Compile(); });
    host.Set(brush, "paint", Color{0.8f, 0.1f, 0.f});
    Check(
        host.Compile().color_.r_ == 0.8f && before.color_.r_ == 0.7f,
        "Replacing an incompatible input corrupted a material snapshot");
    dynamic->Expose("mask", color);
    host.SetSurface(host.DiffuseNode(host.Output(brush, "mask")));
    (void)host.Compile();
    dynamic->Remove(color.first);
    dynamic->Expose("mask", dynamic->Output(dynamic->DiffuseNode({0.f, 1.f, 0.f}), "surface"));
    Reject([&] { (void)host.Compile(); });

    /*
     * An exposed alias must select the internal socket even when its name
     * differs from the source. Check both preview and postprocess entry points.
     */
    const auto left = graph.Group(
        body,
        {
            {"amount", 0.25f}
    });
    const auto right = graph.Group(
        body,
        {
            {"amount", 0.75f}
    });
    const auto a = graph.Bake(left, "alpha", {2, 2});
    const auto b = graph.Bake(right, "alpha", {2, 2});
    Check(
        a->PixelBytes().front() != b->PixelBytes().front(),
        "Group preview selected the wrong source");
    PostGraph  post;
    auto       grade = std::make_shared<ShaderGraph>();
    const auto image = grade->Parameter("pixel", Color{});
    grade->Expose("result", grade->Mix(image, {0.f, 1.f, 0.f}, 0.25f));
    const auto transform = post.nodes_.Group(
        grade,
        {
            {"pixel", post.Image()}
    });
    const auto      lut = post.Compile(post.nodes_.Output(transform, "result"), 9, 2.f);
    const glm::vec3 sample{1.2f, 0.3f, 0.8f};
    Check(
        glm::length(lut->Sample(sample) - (0.75f * sample + glm::vec3{0, 0.25f, 0})) < 0.001f,
        "Group did not preserve the postprocess image");

    /*
     * World publication and surface publication have separate dependency sets.
     */
    const auto sky = graph.Add(NodeKind::BACKGROUND);
    graph.Connect(graph.Output(left, "alpha"), sky, "strength");
    graph.Set(sky, "color", Color{1.f, 1.f, 1.f});
    const auto dim = graph.CompileEnvironment(sky);
    body->Expose("alpha", body->Multiply(amount, 2.f));
    const auto bright = graph.CompileEnvironment(sky);
    Check(
        dim->UniformRadiance() == glm::vec3{0.25f} && bright->UniformRadiance() == glm::vec3{0.5f},
        "A renamed or rewired world input reused stale radiance");

    /*
     * The same producer identity is baked in two scopes. Mutating one call
     * invalidates its texture only, preserving the other instance.
     */
    auto       waves     = std::make_shared<ShaderGraph>();
    const auto frequency = waves->Parameter("frequency", 1.f);
    const auto wave      = waves->Add(
        NodeKind::WAVE,
        {
            {"vector", waves->Uv()},
            { "scale",   frequency}
    });
    waves->Expose("height", waves->Output(wave, "value"));
    graph.SetBakeSize({32, 16});
    const auto low = graph.Group(
        waves,
        {
            {"frequency", 0.75f}
    });
    const auto high = graph.Group(
        waves,
        {
            {"frequency", 1.25f}
    });
    const auto surface =
        graph.PrincipledNode(graph.Output(low, "height"), graph.Output(high, "height"));
    const auto paint = graph.Compile(surface);
    const auto rough = paint.Standard()->metallic_roughness_map_;
    Check(paint.map_ && rough, "Missing group textures");
    graph.Set(low, "frequency", 2.5f);
    const auto changed = graph.Compile();
    Check(
        changed.map_ != paint.map_ && changed.Standard()->metallic_roughness_map_ == rough,
        "Instance-local texture edit leaked into the other binding");
    waves->Set(wave, "detail", 0.5f);
    const auto refreshed = graph.Compile();
    Check(
        refreshed.map_ != changed.map_ && refreshed.Standard()->metallic_roughness_map_ != rough,
        "A shared texture producer failed to invalidate both instances");
    /*
     * A change inside one definition must not rebake an independent branch.
     * Cover an unrelated world edit as well as a live texture change.
     */
    auto       other  = std::make_shared<ShaderGraph>();
    const auto stripe = other->Add(
        NodeKind::WAVE,
        {
            {"vector", other->Uv()},
            { "scale",         3.f}
    });
    other->Expose("height", other->Output(stripe, "value"));
    const auto separate = graph.Group(other);
    const auto split    = graph.Compile(
        graph.PrincipledNode(graph.Output(separate, "height"), graph.Output(high, "height")));
    other->Set(stripe, "scale", 7.f);
    const auto updatedStripe = graph.Compile();
    Check(
        updatedStripe.map_ != split.map_ && updatedStripe.Standard()->metallic_roughness_map_ ==
                                                split.Standard()->metallic_roughness_map_,
        "Editing a definition rebaked another group's texture");
    body->Expose("alpha", amount);
    Check(
        graph.CompileEnvironment(sky)->UniformRadiance() == glm::vec3{0.25f},
        "Independent world edit did not reach the background");
    graph.SetSurface(surface);
    const auto revisited = graph.Compile();
    Check(
        revisited.Standard()->metallic_roughness_map_ ==
            updatedStripe.Standard()->metallic_roughness_map_,
        "World changes invalidated an unrelated surface texture");
    std::weak_ptr<ShaderGraph> lifetime = waves;
    waves.reset();
    graph.Remove(low);
    graph.Remove(high);
    Check(lifetime.expired() && refreshed.shader_program_, "A published group retained its editor");
}

/**
 * @brief Rewire a metal after the first frame and reactivate the dormant color graph.
 * @param render Draw one immutable snapshot and return the measured RGB response.
 * @param builds Read the native pipeline build counter, or zero for tracing.
 * @param realtime Expect the scalar-width viewport closure when true.
 * @throws std::runtime_error For stale inputs, snapshot corruption or pipeline churn.
 */
template <typename DrawFrame, typename BuildCount>
void CheckMetallicEdits(DrawFrame render, BuildCount builds, bool realtime) {
    ShaderGraph editor;
    const auto  node    = editor.MetallicNode({0.94f, 0.17f, 0.05f}, 0.62f);
    const auto  initial = editor.Compile(node);
    const auto  red     = render(initial);
    /*
     * Choose and build the next graph from the observed frame. No layout,
     * node list or expression program is supplied when creating a device.
     */
    Check(red.r > red.b, "Metallic color did not reach the first frame");
    const auto path  = editor.LightPath();
    auto       gain  = editor.Multiply(path, 0.96f);
    const auto depth = 1u + static_cast<unsigned>(std::abs(red.r - red.b) * 100.f) % 7u;
    for (unsigned i = 0; i < depth; ++i) {
        gain = editor.Multiply(gain, 0.99f);
    }
    const auto signal = editor.Rgb(0.08f, 0.2f, gain);
    editor.Connect(signal.first, signal.second, node, "baseColor");
    const auto blueMaterial = editor.Compile(node);
    const auto blue         = render(blueMaterial);
    Check(blue.b > blue.r, "Live color connection was ignored");
    editor.SetProperty(node, "fresnelType", "PHYSICAL_CONDUCTOR");
    editor.Set(node, "ior", glm::vec3{1.6f, 0.9f, 2.8f});
    editor.Set(node, "extinction", glm::vec3{0.3f, 2.9f, 0.6f});
    const auto optical  = editor.Compile(node);
    const auto physical = render(optical);
    Check(physical.g > physical.b && physical.g > physical.r, "Metal mode was not updated");
    const auto warm  = builds();
    const auto green = editor.Rgb(0.07f, editor.Multiply(path, 0.82f), 0.23f);
    editor.Connect(green.first, green.second, node, "baseColor");
    editor.Set(node, "edgeTint", Color{0.8f, 0.7f, 0.65f});
    editor.Set(signal.first, "red", 0.19f);
    const auto dormant = editor.Compile(node);
    Check(
        optical.shader_program_ == dormant.shader_program_ && physical == render(dormant),
        "Dormant branch edits invalidated the live surface");
    editor.SetProperty(node, "fresnelType", "F82");
    const auto edited   = editor.Compile(node);
    const auto response = render(edited);
    Check(response.g > response.b && response != physical, "Reactivated stale color graph");
    for (unsigned frame = 0; frame < 8; ++frame) {
        editor.Set(node, "roughness", 0.38f + 0.03f * frame);
        const auto changed = render(editor.Compile(node));
        Check(changed.g > changed.b, "A roughness edit changed the active color connection");
        Check(
            render(blueMaterial) == blue && render(initial) == red && render(edited) == response,
            "Previously published metal snapshot changed");
    }
    Check(builds() == warm, "Metal mode replay recompiled a resident pipeline");

    /*
     * Keep the active color program. Change only the tangent controls and
     * alternate with a previously published version of this exact graph.
     */
    editor.Set(node, "roughness", 0.62f);
    bool changedDirection = false;
    for (unsigned frame = 0; frame < 8; ++frame) {
        editor.Set(node, "anisotropy", 0.1f * (frame + 1));
        editor.Set(node, "rotation", 0.0625f * frame);
        const auto highlight = render(editor.Compile(node));
        changedDirection |= glm::length(highlight - response) > 1.e-4f;
        Check(render(edited) == response, "Tangent edit changed an earlier graph");
    }
    Check(changedDirection == !realtime, "Unexpected graph anisotropy response");
    Check(builds() == warm, "Editing graph anisotropy built another pipeline");
}

/**
 * @brief Integrate continuous Toon cones under an unoccluded unit environment.
 * @param backend Required path integrator, with no device fallback.
 * @throws std::runtime_error For an incorrect density, axis, throughput or material snapshot.
 */
void CheckToonSampling(TraceBackend backend) {
    ShaderGraph graph;
    Reject([&] { (void)graph.ToonNode(1.f, 0.5f, 0.f, "INVALID"); });
    const auto core = graph.ToonNode({1, 1, 1}, 0.25f);
    const auto hard = graph.Compile(core);
    graph.SetProperty(core, "component", std::string{"GLOSSY"});
    graph.Set(core, "smooth", 0.25f);
    const auto soft = graph.Compile();
    Check(
        hard.Standard()->microfacet_ == MicrofacetModel::TOON_DIFFUSE &&
            soft.Standard()->microfacet_ == MicrofacetModel::TOON_GLOSSY && hard.ForwardGraph() &&
            soft.ForwardGraph() &&
            hard.ForwardGraph()->Standard()->microfacet_ == MicrofacetModel::DIFFUSE &&
            soft.ForwardGraph()->Standard()->microfacet_ == MicrofacetModel::DIFFUSE,
        "Toon mode edit changed an earlier snapshot or the forward lobe");

    /*
     * Sample a small cap from an oblique view. At this angle the two
     * axes separate without clipping the cap on the geometric horizon.
     */
    const glm::vec3 eye{0.6f, 0.f, 0.8f};
    constexpr float kPi    = std::numbers::pi_v<float>;
    const float     angle  = kPi / 8.f;
    const float     height = 1.f - std::cos(angle);
    for (auto mode : {MicrofacetModel::TOON_DIFFUSE, MicrofacetModel::TOON_GLOSSY}) {
        Detail::TraceSurface surface;
        surface.microfacet_ = mode;
        surface.normal_ = surface.geometric_ = {0, 0, 1};
        surface.specular_                    = {angle, 0, height};
        const bool diffuse                   = mode == MicrofacetModel::TOON_DIFFUSE;
        const auto axis = diffuse ? surface.normal_ : glm::reflect(-eye, surface.normal_);
        for (unsigned i = 0; i < 64; ++i) {
            const float u      = (i + 0.5f) / 64;
            const auto  sample = Detail::SampleTraceReflection(surface, eye, {0.5f, 1 - u, u});
            float       pdf{};
            const auto gain = Detail::EvaluateTraceScattering(surface, eye, sample.direction_, pdf);
            Check(
                !sample.delta_ && sample.diffuse_ == diffuse &&
                    std::abs(glm::dot(axis, sample.direction_) - (1.f - u * height)) < 1.e-6f &&
                    std::abs(2.f * kPi * height * pdf - 1.f) < 1.e-6f && gain == glm::vec3{pdf},
                "Toon cap probability or axis mismatch");
        }
    }

    /*
     * Integrating the linear fade against sin(theta) gives the mean
     * throughput below. A cosine PDF or a second cosine factor changes
     * both measurements. The light sampler also participates through MIS.
     */
    Scene                      scene;
    const std::array<float, 6> white{1, 1, 1, 1, 1, 1};
    scene.environment_      = Environment::FromEquirectangular({2, 1}, white);
    const auto         mesh = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(8, 8), hard);
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 3);
    auto renderer              = Host();
    renderer.options_.backend_ = backend;
    renderer.SetSize(16, 16);
    renderer.SetSampling(128, 1);
    const auto measure = [&](const MeshMaterial& material, float expected) {
        mesh->SetMaterial(material);
        const auto frame = renderer.Render(scene, camera);
        Check(bool(frame), frame.error_);
        Check(
            frame.backend_ == backend && frame.gpu_integration_ == (backend != TraceBackend::CPU) &&
                frame.linear_pixels_.size() == 256,
            "Unexpected Toon integration device");
        glm::dvec3 sum{};
        for (const auto& pixel : frame.linear_pixels_) {
            sum += glm::dvec3{pixel.r_, pixel.g_, pixel.b_};
        }
        const auto mean = sum / 256.0;
        std::cout << "Toon unit sky device " << int(backend) << " expected " << expected << " mean "
                  << mean.x << '\n';
        Check(
            glm::all(glm::lessThan(glm::abs(mean - double(expected)), glm::dvec3{0.012})),
            "Toon environment integral mismatch");
    };
    measure(hard, 1.f);
    measure(
        soft,
        (1.f - (std::sin(2 * angle) - std::sin(angle)) / angle) / (1.f - std::cos(2 * angle)));
}

/**
 * @brief Test nested shader closures against direct superposition and independently executed
 * graphs.
 * @param backend Required native integrator, never replaced by a fallback.
 * @param executable Blender executable for external checks, or empty for local tests.
 * @throws std::runtime_error On an invalid branch weight, device, sample or render.
 */
void CheckClosures(TraceBackend backend, const std::filesystem::path& executable = {}) {
    CheckToonSampling(backend);
    ShaderGraph graph;
    Scene       scene;
    const auto  plane = std::make_shared<PlaneGeometry>(8, 8);
    const auto  mesh  = scene.CreateChild<Mesh>(plane, graph.Diffuse({1, 1, 1}));
    const auto  sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    sun->position_.Set(0.5f, 0.35f, 1.f);
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 3);
    auto renderer = Host();
    renderer.SetSize(16, 16);
    renderer.SetSampling(2, 0);
    renderer.options_.backend_ = backend;

    /*
     * Keep individual leaves as a second oracle independent of the graph
     * weight code. In particular additive branches must not be normalized.
     */
    const auto matte  = graph.DiffuseNode({0.7f, 0.1f, 0.18f});
    const auto gloss  = graph.GlossyNode({0.13f, 0.66f, 0.45f}, 0.42f);
    const auto broad  = graph.GlossyNode({0.8f, 0.4f, 0.1f}, 0.82f);
    const auto metal  = graph.PrincipledNode({0.1f, 0.34f, 0.72f}, 0.63f, 0.65f);
    const auto render = [&](const MeshMaterial& material, std::string_view name) {
        mesh->SetMaterial(material);
        const auto frame = renderer.Render(scene, camera);
        Check(bool(frame), frame.error_);
        Check(
            frame.backend_ == backend && frame.gpu_integration_ == (backend != TraceBackend::CPU),
            "Closure test used an unexpected device");
        if (!name.empty() && !executable.empty()) {
            CheckReferenceFrame(
                frame, Detail::RenderCycles(scene, camera, renderer.options_, executable), name);
        }
        if (!name.empty() && backend != TraceBackend::CPU) {
            auto host              = Host();
            host.options_          = renderer.options_;
            host.options_.backend_ = TraceBackend::CPU;
            CheckReferenceFrame(frame, host.Render(scene, camera), name, "CPU");
        }
        if (!renderer.options_.allow_bindless_) {
            Check(frame.bindless_texture_count_ == 0, "Packed closure test used an indexed image");
        }
        Check(frame.linear_pixels_.size() == 256, "Missing pixels in closure test");
        const auto first = frame.linear_pixels_.front();
        return glm::vec3{first.r_, first.g_, first.b_};
    };
    CheckGroupEdits(
        [&](const MeshMaterial& value) { return render(value, {}); }, [] { return 0u; });
    CheckMetallicEdits(
        [&](const MeshMaterial& value) { return render(value, {}); }, [] { return 0u; }, false);
    const auto a = render(graph.Compile(matte), {});
    const auto b = render(graph.Compile(gloss), {});
    const auto c = render(graph.Compile(broad), {});
    const auto d = render(graph.Compile(metal), {});
    const auto check =
        [&](ShaderNodeId root, std::string_view name, glm::vec3 expected, unsigned count) {
            const auto  material = graph.Compile(root);
            const auto& set      = material.Standard()->closures_;
            Check(set && set->leaves_.size() == count, "Lost or duplicated closure");
            const auto actual = render(material, name);
            Check(glm::length(actual - expected) < 1.e-5f, name);
        };
    const auto path   = graph.LightPath();
    const auto factor = graph.Multiply(path, 0.375f);
    const auto pair   = graph.MixShader(matte, gloss, factor);
    check(pair, "Diffuse and glossy", glm::mix(a, b, 0.375f), 2);
    const auto combined = graph.AddShader(pair, broad);
    check(combined, "Independent GGX widths", glm::mix(a, b, 0.375f) + c, 3);
    const auto nested = graph.MixShader(combined, graph.AddShader(pair, metal), 0.75f);
    check(nested, "Shared BSDF graph", glm::mix(a, b, 0.375f) + glm::mix(c, d, 0.75f), 4);
    check(graph.MixShader(gloss, matte, path), "Zero glossy weight", a, 2);

    /*
     * Two distinct maps and one varying mix mask must keep independent
     * samples at every covered point, including all four UV quadrants.
     */
    const auto uv    = graph.Uv();
    const auto tile  = graph.Checker({1, 0, 0}, {0, 0, 1}, 2.f);
    const auto other = graph.Checker({0, 1, 0}, {1, 0, 0}, 2.f);
    graph.Connect(uv.first, uv.second, tile.first, "vector");
    graph.Connect(uv.first, uv.second, other.first, "vector");
    const auto masks  = graph.MixShader(matte, gloss, graph.Output(tile, "value"));
    const auto masked = graph.Compile(masks);
    Check(
        masked.Standard()->closures_ && masked.Standard()->closures_->masks_.size() == 1,
        "Missing UV weights");
    const auto maskedValue = render(masked, "Spatial BSDF mix");
    Check(
        std::min(glm::length(maskedValue - a), glm::length(maskedValue - b)) < 1.e-5f,
        "Unexpected checker blend");
    const auto maskedGain = graph.Multiply(graph.Output(tile, "value"), factor);
    const auto product    = graph.MixShader(matte, gloss, maskedGain);
    const auto driven     = render(graph.Compile(product), "UV times Light Path");
    Check(
        glm::length(driven - glm::mix(a, maskedValue, 0.375f)) < 1.e-5f,
        "Lost spatial factor or path gain");

    /*
     * Keep two independent spatial inputs and share the first mask across
     * several numeric operators. Clamp only at the Mix Shader boundary.
     */
    const auto extra = graph.Checker({0, 1, 0}, {0, 0, 1}, 4.f);
    graph.Connect(uv.first, uv.second, extra.first, "vector");
    const auto secondMask = graph.Output(extra, "value");
    const auto secondHit  = render(graph.Compile(graph.MixShader(matte, gloss, secondMask)), {});
    const auto combine =
        graph.Math("MULTIPLY_ADD", maskedGain, 2.f, graph.Multiply(secondMask, factor));
    const auto bias = graph.Math("SUBTRACT", combine, 0.125f);
    const auto weighted =
        graph.Math("MAXIMUM", bias, graph.Multiply(graph.Output(tile, "value"), factor));
    const auto multi = graph.Compile(graph.MixShader(matte, gloss, weighted));
    Check(
        multi.Standard()->closures_ && multi.Standard()->closures_->masks_.size() == 2,
        "Mixed UV weights failed to share mask storage");
    const auto firstBit  = glm::length(maskedValue - b) < 1.e-5f ? 1.f : 0.f;
    const auto secondBit = glm::length(secondHit - b) < 1.e-5f ? 1.f : 0.f;
    const auto expectedWeight =
        std::clamp(0.75f * firstBit + 0.375f * secondBit - 0.125f, 0.f, 1.f);
    const auto evaluated = render(multi, "Two UV masks and per-ray arithmetic");
    Check(
        glm::length(evaluated - glm::mix(a, b, expectedWeight)) < 1.e-5f,
        "Incorrect mask arithmetic");

    const auto ramp = graph.Add(
        NodeKind::GRADIENT,
        {
            {"vector", uv}
    });
    const auto raised    = graph.Bump(ShaderLink{ramp, "value"}, 0.4f);
    const auto lowered   = graph.Bump(ShaderLink{ramp, "value"}, 0.6f, 1.f, true);
    const auto up        = graph.DiffuseNode({0.5f, 0.25f, 0.1f}, 0.f, raised);
    const auto down      = graph.GlossyNode({0.23f, 0.11f, 0.16f}, 0.67f, lowered);
    const auto separate  = graph.MixShader(up, down, 0.35f);
    const auto upLight   = render(graph.Compile(up), {});
    const auto downLight = render(graph.Compile(down), {});
    check(separate, "Independent bump frames", glm::mix(upLight, downLight, 0.35f), 2);

    const auto clear   = graph.Add(NodeKind::TRANSPARENT);
    const auto covered = graph.Compile(graph.MixShader(clear, nested, 0.25f));
    Check(
        covered.opacity_ == 0.25f && covered.Transparent() && covered.Standard()->closures_ &&
            covered.Standard()->closures_->leaves_.size() == 4,
        "Coverage discarded a nested scattering branch");

    const auto textured =
        graph.MixShader(graph.EmissionNode(tile), graph.EmissionNode(other), factor);
    const auto colors = render(graph.Compile(textured), "Two emission maps");
    Check(std::abs(colors.r + colors.g + colors.b - 1.f) < 1.e-5f, "Lost weighted texture");
    if (backend != TraceBackend::CPU) {
        renderer.options_.allow_bindless_ = false;
        const auto packed                 = render(masked, "Packed mask");
        const auto packedColors           = render(graph.Compile(textured), "Packed emission maps");
        Check(
            glm::length(packed - maskedValue) < 1.e-6f &&
                glm::length(packedColors - colors) < 1.e-6f,
            "Packed and indexed closure samples disagree");
        renderer.options_.allow_bindless_ = true;
    }
    /*
     * Each shared subgraph has two consumers per level. Enumerating root-to-leaf
     * paths here would create millions of copies of three actual closures.
     */
    auto shared = pair;
    for (int i = 0; i < 22; ++i) {
        shared = graph.MixShader(graph.AddShader(shared, broad), shared, 0.5f);
    }
    check(shared, {}, glm::mix(a, b, 0.375f) + c * 11.f, 3);
    Check(
        glm::length(render(graph.Translucent({1, 1, 1}), "Front light")) < 1.e-6f,
        "Translucent BSDF reflected front light");

    /*
     * Exercise both MIS strategies and the residual variate after picking a lobe.
     * Independent path sequences are compared over 32768 samples per frame.
     */
    sun->intensity_ = 0;
    renderer.SetSampling(128, 1);
    const auto white   = graph.DiffuseNode({1, 1, 1});
    const auto finish  = graph.GlossyNode({1, 1, 1}, 0.45f);
    const auto emitter = graph.MixShader(graph.EmissionNode({1, 1, 1}), broad, 0.25f);
    const auto panel =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(40, 40), graph.Compile(emitter));
    panel->position_.Set(0.03125f, 0, 6);
    const auto mean = [](const TraceResult& frame) {
        Check(bool(frame), frame.error_);
        Check(frame.linear_pixels_.size() == 256, "Missing indirect closure samples");
        glm::dvec3 total{};
        for (const auto& pixel : frame.linear_pixels_) {
            total += glm::dvec3{pixel.r_, pixel.g_, pixel.b_};
        }
        return glm::vec3{total / 256.0};
    };
    const auto compare = [&](ShaderNodeId surface, std::string_view name) {
        mesh->SetMaterial(graph.Compile(surface));
        const auto frame = renderer.Render(scene, camera);
        const auto value = mean(frame);
        Check(
            frame.backend_ == backend && frame.gpu_integration_ == (backend != TraceBackend::CPU),
            "Indirect closure test used an unexpected device");
        auto reference = value;
        if (!executable.empty()) {
            reference = mean(Detail::RenderCycles(scene, camera, renderer.options_, executable));
        } else if (backend != TraceBackend::CPU) {
            auto host              = Host();
            host.options_          = renderer.options_;
            host.options_.backend_ = TraceBackend::CPU;
            reference              = mean(host.Render(scene, camera));
        }
        const auto error = glm::abs(value - reference);
        std::cout << name << " mean " << value.r << " " << value.g << " " << value.b
                  << " reference " << reference.r << " " << reference.g << " " << reference.b
                  << '\n';
        Check(glm::all(glm::lessThan(error, glm::vec3{0.01f})), name);
        return value;
    };
    const auto receiver = graph.MixShader(white, finish, factor);
    const auto energy   = compare(receiver, "Glossy and diffuse MIS");
    Check(energy.r > 0.6f && energy.r < 0.76f, "Unexpected radiance from mixed emitter");
    panel->SetMaterial(graph.Emission(graph.Rgb(
        graph.Output(path, "isReflectionRay"),
        graph.Output(path, "isDiffuseRay"),
        graph.Output(path, "isGlossyRay"))));
    const auto flags = compare(receiver, "Mixed reflection events");
    Check(
        std::abs(flags.r - flags.g - flags.b) < 1.e-4f && std::min(flags.g, flags.b) > 0,
        "Selected reflection lobe did not reach the emitter");
    panel->position_.Set(0.03125f, 0, -1);
    panel->SetMaterial(graph.Emission({1, 1, 1}, graph.Output(path, "isTransmissionRay")));
    const auto glass = graph.GlassNode({1, 1, 1}, 0.f, 1.f);
    const auto transmitted =
        compare(graph.MixShader(white, glass, factor), "Discrete glass transmission");
    Check(
        std::abs(transmitted.r - 0.375f) < 0.01f,
        "Delta path weight lost the selection probability");
    /*
     * The panel is behind the receiver. Reflected paths cannot reach it.
     * A diffuse transmission increments only the transmission depth.
     */
    panel->SetMaterial(graph.Emission(graph.Rgb(
        graph.Output(path, "isTransmissionRay"),
        graph.Output(path, "isDiffuseRay"),
        graph.Output(path, "transmissionDepth"))));
    const auto sheet     = graph.TranslucentNode({1, 1, 1});
    const auto scattered = compare(sheet, "Diffuse transmission events");
    /*
     * Only BSDF hits carry scattering flags. Directly sampled emitter
     * connections have their own event. Test the flags together and
     * measure the full hemisphere separately with unconditional emission.
     */
    Check(
        scattered.r > 0 && std::abs(scattered.r - scattered.g) < 1.e-5f &&
            std::abs(scattered.r - scattered.b) < 1.e-5f,
        "Translucent BSDF lost the transmitted hemisphere or path flags");
    panel->SetMaterial(graph.Emission(graph.Rgb(
        graph.Output(path, "isReflectionRay"),
        graph.Output(path, "isGlossyRay"),
        graph.Output(path, "diffuseDepth"))));
    const auto rejected = compare(sheet, "Diffuse transmission exclusions");
    Check(glm::length(rejected) < 1.e-5f, "Translucency changed a reflection counter");
    panel->SetMaterial(graph.Emission({1, 1, 1}));
    const auto integral = compare(sheet, "Diffuse transmission hemisphere");
    Check(
        glm::all(glm::greaterThan(integral, glm::vec3{0.96f})) &&
            glm::all(glm::lessThan(integral, glm::vec3{1.01f})),
        "Diffuse transmission did not conserve energy");

    /*
     * Every valid direction from the rough boundary hits the oversized panel.
     * Hold the node and mesh fixed when switching the sampling distribution.
     * Check one tint per crossing with both light and BSDF sampling enabled.
     */
    const auto boundary = graph.RefractionNode({0.5f, 0.75f, 1.f}, 0.72f, 1.45f);
    const auto beckmann = compare(boundary, "Rough Beckmann transmission");
    graph.SetProperty(boundary, "distribution", "GGX");
    const auto ggx = compare(boundary, "Rough GGX transmission");

    /*
     * Integrating the full GGX evaluator over the hemisphere gives 1.05738.
     * Direct light samples can reach the outer arc beyond the Snell cone.
     * A unit upper bound applies only to the visible-normal sampling term.
     */
    Check(
        std::abs(beckmann.b - 1.f) < 0.01f && std::abs(ggx.b - 1.05738f) < 0.01f,
        "Rough transmission integral differs from the hemispherical response");
    for (const glm::vec3 flux : {beckmann, ggx}) {
        Check(
            std::abs(flux.r - 0.5f * flux.b) < 1.e-5f && std::abs(flux.g - 0.75f * flux.b) < 1.e-5f,
            "Rough refraction lost light or tinted the same crossing twice");
    }

    /*
     * Isolate sampled paths. The shadow ray to a directly sampled emitter
     * has no selected BSDF and must leave all three counters at zero.
     */
    panel->SetMaterial(graph.Emission(graph.Rgb(
        graph.Output(path, "isTransmissionRay"),
        graph.Output(path, "isGlossyRay"),
        graph.Output(path, "transmissionDepth"))));
    graph.Set(boundary, "color", Color{1, 1, 1});
    const auto events = compare(boundary, "Rough transmission events");
    Check(
        events.r > 0 && std::abs(events.r - events.g) < 1.e-5f &&
            std::abs(events.r - events.b) < 1.e-5f,
        "A sampled refraction did not advance glossy transmission");
    std::cout << "Closure tests passed on " << int(backend) << '\n';
}

/**
 * @brief Measure ray length at multiple clip distances, including perspective corners.
 * @param backend Explicit tracing device. CPU fallback is a failure.
 * @param executable Optional Blender executable for independent full-frame comparisons.
 * @throws std::runtime_error For invalid renders or inaccurate radiance.
 */
void CheckFalloff(TraceBackend backend, const std::filesystem::path& executable = {}) {
    ShaderGraph graph;
    const auto  power = graph.LightFalloff(0.125f, 4.f);
    const auto  flat  = graph.Output(power, "constant");
    Scene       scene;
    const auto  mesh = scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(20, 20), graph.Emission({1, 0.5f, 0.25f}, flat));
    auto renderer = Host();
    renderer.SetSize(16, 16);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;
    OrthographicCamera camera{-1, 1, 1, -1, 0.25f, 20};
    const auto         sample = [&](float depth) {
        camera.position_.Set(0, 0, depth + camera.NearPlane());
        const auto frame = renderer.Render(scene, camera);
        Check(bool(frame), frame.error_);
        Check(frame.backend_ == backend, "Unexpected falloff device fallback");
        if (!executable.empty()) {
            const auto reference =
                Detail::RenderCycles(scene, camera, renderer.options_, executable);
            CheckReferenceFrame(frame, reference, "Falloff");
        }
        return frame.linear_pixels_.front();
    };
    const auto near = sample(2);
    const auto far  = sample(4);
    Check(
        std::abs(near.r_ - 0.25f) < 1.e-5f && std::abs(far.r_ - 1.6f) < 1.e-5f &&
            std::abs(far.b_ - 0.4f) < 1.e-5f,
        "Clipped or stale HDR falloff");

    /*
     * At a ninety-degree field of view, every sample in the corner pixel is
     * farther from the near plane than any sample in the central pixel.
     */
    auto wide = MakePerspectiveCamera(90, 1);
    wide.position_.Set(0, 0, 2.f + wide.NearPlane());
    const auto frame = renderer.Render(scene, wide);
    Check(bool(frame), frame.error_);
    const auto center = frame.linear_pixels_[8 * 16 + 8].r_;
    const auto corner = frame.linear_pixels_.front().r_;
    Check(
        frame.backend_ == backend && center >= 0.24999f && center < 0.263f && corner > 0.9f &&
            corner <= 1.126f,
        "Perspective falloff used axial depth");

    /*
     * A shared subexpression must execute only once even when consumed twice.
     * These instructions depend on hit distance, so baking UVs cannot pass.
     */
    const auto  sum      = graph.Math("ADD", flat, power);
    const auto  square   = graph.Math("MULTIPLY", sum, sum);
    const auto  gain     = graph.Math("DIVIDE", square, 0.5f);
    const auto  scripted = graph.Emission({1, 0.5f, 0.25f}, gain);
    const auto& binding  = *scripted.Standard()->view_response_;
    Check(
        binding.TraceRows() == 3 * Detail::ViewResponse::COUNT + 5,
        "Runtime graph duplicated a shared instruction");
    mesh->SetMaterial(scripted);
    const auto computed = sample(2);
    Check(std::abs(computed.r_ - 0.1953125f) < 1.e-5f, "Incorrect material instruction stream");
    graph.Set(gain, "b", 0.f);
    mesh->SetMaterial(graph.Compile());
    Check(sample(2).r_ == 0, "Runtime safe divide failed");
    mesh->SetMaterial(scripted);
    Check(
        std::abs(sample(2).r_ - computed.r_) < 1.e-5f, "Material edit changed a retained program");

    const auto delta   = graph.Math("SUBTRACT", graph.Output(power, "linear"), 0.375f);
    const auto root    = graph.Math("SQRT", graph.Math("ABSOLUTE", delta));
    const auto bounded = graph.Math("MAXIMUM", graph.Math("MINIMUM", root, 0.6f), 0.4f);
    const auto inside  = graph.Math(
        "MULTIPLY",
        graph.Math("GREATER_THAN", bounded, 0.45f),
        graph.Math("LESS_THAN", bounded, 0.55f));
    mesh->SetMaterial(graph.Emission({1, 1, 1}, graph.Math("ADD", bounded, inside)));
    Check(std::abs(sample(2).r_ - 1.5f) < 1.e-5f, "Invalid material comparison or live lane");

    /*
     * Clamp the mixing factor at one without clipping the direct HDR output above.
     */
    mesh->SetMaterial(graph.Emission(graph.Mix({1, 0, 0}, {0, 1, 0}, flat)));
    const auto clipped = sample(4);
    Check(clipped.r_ == 0 && clipped.g_ == 1, "Unbounded falloff escaped a clamped mix");

    /*
     * With an index-matched interface at z=2, the secondary ray starts on
     * the interface. The camera is twice as far from the emitter.
     */
    mesh->SetMaterial(graph.Emission({1, 0.5f, 0.25f}, flat));
    const auto glass = graph.Add(
        NodeKind::GLASS,
        {
            {       "color", Color{1, 1, 1}},
            {   "roughness",            0.f},
            {         "ior",            1.f},
            {"distribution",          "GGX"}
    });
    const auto pane =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(4, 4), graph.Compile(glass));

    /*
     * Keep the pane diagonal off the camera sample centers. Coincident shared
     * edges produce sixteen black pixels in the one-sample Cycles reference.
     */
    pane->position_.Set(0.03125f, 0, 2);
    renderer.SetSampling(1, 1);
    const auto secondary = sample(4);
    Check(std::abs(secondary.r_ - near.r_) < 1.e-5f, "Falloff retained the previous segment");
    std::cout << "Falloff hits " << int(backend) << " near " << near.r_ << " far " << far.r_
              << " program " << computed.r_ << " secondary " << secondary.r_ << " center " << center
              << " corner " << corner << '\n';
}

/**
 * @brief Compile a postprocess graph once and verify immutable grading on a host frame.
 * @throws std::runtime_error If RGB interpolation, high dynamic range or isolation is lost.
 */
void CheckPostGraph() {
    PostGraph  fx;
    const auto image = fx.Image();
    const auto tint  = fx.nodes_.Mix(image, {0, 1, 0}, 0.25f);
    const auto grade = fx.Compile(tint, 9, 2.f);
    fx.nodes_.Set(tint, "factor", 0.75f);
    const auto      changed = fx.Compile(tint, 9, 2.f);
    const glm::vec3 test{1.27f, 0.13f, 0.82f};
    const auto      expected = 0.75f * test + glm::vec3{0, 0.25f, 0};
    Check(
        glm::length(grade->Sample(test) - expected) < 0.001f &&
            glm::length(changed->Sample(test) - expected) > 0.5f,
        "Post graph did not preserve its three-dimensional lookup");
    Reject([&] { (void)fx.Compile(tint, 1); });
    Reject([&] { (void)fx.Compile(fx.nodes_.Facing()); });
    Reject([&] { (void)fx.Compile(fx.nodes_.Checker({0, 0, 1}, {1, 0, 0})); });
    PostGraph other;
    Reject([&] { (void)other.Compile(image); });

    Scene       scene;
    ShaderGraph paint;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(4, 4), paint.Emission({0.6f, 0, 0}));
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 2);
    auto host = Host();
    host.SetSize(8, 8);
    host.SetSampling(1, 0);
    const auto raw             = host.Render(scene, camera);
    host.options_.color_grade_ = grade;
    const auto graded          = host.Render(scene, camera);
    Check(
        raw && graded && raw.image_.pixels_[1] == 0 && graded.image_.pixels_[1] > 90 &&
            raw.linear_pixels_[0].r_ == graded.linear_pixels_[0].r_ &&
            raw.linear_pixels_[0].g_ == graded.linear_pixels_[0].g_,
        "Trace grading changed the linear output or missed display conversion");
    std::cout << "Verified post graph interpolation and ungraded linear frame\n";
}

/**
 * @brief Save one camera and model in each viewport mode for visual review.
 * @param directory New or existing destination for the PNG captures.
 * @throws std::runtime_error If a capture cannot be rendered or written.
 */
void CaptureViewport(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    constexpr int    kWidth = 672, kHeight = 512;
    ViewportRenderer renderer{kWidth, kHeight};
    Scene            scene;
    scene.SetMsaaSamples(4);
    scene.background_ = Color{0.017f, 0.024f, 0.042f};
    PerspectiveCamera camera{34.f, float(kWidth) / kHeight};
    camera.position_.Set(0, 0.65f, 6.2f);
    camera.LookAt(0, 0, 0);
    ShaderGraph graph;
    const auto  facing = graph.Facing();
    const auto  edge   = graph.Sum(graph.Multiply(facing, facing), graph.Fresnel());
    const auto  color  = graph.Mix({0.025f, 0.21f, 0.55f}, {0.29f, 0.99f, 0.8f}, edge);
    scene.CreateChild<Mesh>(
        std::make_shared<TorusKnotGeometry>(1.f, 0.32f, 168, 24),
        graph.Principled(color, 0.32f, 0.16f));
    scene.CreateChild<DirectionalLight>(Color{1, 0.89f, 0.74f}, 3.5f)->position_.Set(-2, 3, 4);
    scene.CreateChild<DirectionalLight>(Color{0.45f, 0.63f, 1}, 2.4f)->position_.Set(1, 1, -2);
    scene.CreateChild<AmbientLight>(Color{0.4f, 0.5f, 0.8f}, 0.38f);
    const auto capture = [&](const char* name) {
        const auto image = renderer.Render(scene, camera);
        Check(image.pixels_.size() == 4 * kWidth * kHeight, "Incomplete viewport capture");
        Detail::WritePng(image, directory / name, true);
    };
    capture("realtime.png");
    PostGraph grade;
    renderer.SetColorGrade(
        grade.Compile(grade.nodes_.Mix(grade.Image(), {0.57f, 0.16f, 0.05f}, 0.16f)));
    capture("post.png");
    renderer.SetColorGrade(nullptr);
    renderer.SetWorkbench();
    capture("studio.png");
    renderer.SetWorkbench(WorkbenchStyle::NORMAL);
    capture("normal.png");
    renderer.SetWorkbench(WorkbenchStyle::WIREFRAME);
    capture("wireframe.png");
    renderer.SetMode(RenderMode::PATH_TRACING);
    renderer.SetTraceBackend(TraceBackend::AUTO);
    renderer.SetSampling(256, 3);
    capture("path.png");
}

/**
 * @brief Exercise all native viewport modes on one scene without changing its materials.
 * @param backend Requested raster device.
 * @param angle Optional ANGLE library directory.
 * @throws std::runtime_error For stale camera, material, frame size or grade state.
 */
void CheckViewport(Backend backend, const std::filesystem::path& angle) {
    ViewportRenderer renderer{
        32, 32, {.backend_ = backend, .angle_library_directory_ = angle}
    };
    renderer.SetSampling(1, 0);
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 3);
    Scene       scene;
    ShaderGraph graph;
    const auto  mesh = scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(1.5f, 1.5f), graph.Emission({0, 0, 1}));
    scene.SetOverrideMaterial(graph.Emission({1, 0, 0}));
    const auto     saved    = scene.override_material_;
    const auto     snapshot = mesh->GetMaterial().shader_program_;
    constexpr auto kCenter  = 4 * (16 * 32 + 16);
    const auto     authored = renderer.Render(scene, camera);
    renderer.SetWorkbench();
    const auto studio = renderer.Render(scene, camera);
    renderer.SetWorkbench(WorkbenchStyle::NORMAL);
    const auto normals = renderer.Render(scene, camera);
    renderer.SetWorkbench(WorkbenchStyle::WIREFRAME);
    const auto edges = renderer.Render(scene, camera);
    Check(
        authored.pixels_[kCenter] > 240 && authored.pixels_[kCenter + 2] < 4 &&
            studio.pixels_[kCenter + 1] > 40 && normals.pixels_[kCenter + 2] > 240 &&
            normals.pixels_ != studio.pixels_ && edges.pixels_ != normals.pixels_ &&
            std::count(edges.pixels_.begin(), edges.pixels_.end(), 255) > 0,
        "Workbench display did not switch material modes");
    renderer.SetMode(RenderMode::REALTIME);
    Check(
        renderer.Render(scene, camera).pixels_ == authored.pixels_ &&
            scene.override_material_ == saved && mesh->GetMaterial().shader_program_ == snapshot,
        "Workbench changed the scene override or published material");
    scene.ClearOverrideMaterial();
    PostGraph fx;
    renderer.SetColorGrade(fx.Compile(fx.nodes_.Mix(fx.Image(), {0, 1, 0}, 0.5f), 9));
    const auto shaded = renderer.Render(scene, camera);
    renderer.SetWorkbench();
    const auto gradedStudio = renderer.Render(scene, camera);
    Check(
        gradedStudio.pixels_[kCenter + 1] > studio.pixels_[kCenter + 1],
        "Workbench bypassed the postprocess graph");
    renderer.SetMode(RenderMode::PATH_TRACING);
    const auto path = renderer.Render(scene, camera);
    Check(
        shaded.pixels_[kCenter + 1] > 100 && shaded.pixels_[kCenter + 2] > 100 &&
            path.pixels_[kCenter + 1] > 100 && path.pixels_[kCenter + 2] > 100,
        "Viewport grade did not reach both display paths");
    renderer.SetColorGrade(nullptr);
    renderer.SetSize(24, 16);
    renderer.SetMode(RenderMode::REALTIME);
    const auto resized = renderer.Render(scene, camera);
    Check(
        resized.pixels_.size() == 24 * 16 * 4 && resized.pixels_[4 * (8 * 24 + 12) + 1] < 5,
        "Stale grade or viewport dimensions");
    std::cout << "Verified native realtime, studio, normals, wireframe and path viewport\n";
}

#if defined(NXR_RENDER_HAS_DAWN)
/**
 * @brief Compare every atlas lookup against the same image sampled through the ordinary pipeline.
 * @param renderer Native WebGPU target reused across material changes.
 * @throws std::runtime_error For a dropped branch, atlas seam or pipeline rebuild.
 */
void CheckDawnClosureImages(WebGpuRenderer& renderer) {
    TextureSampling tile;
    tile.wrap_u_         = TextureSampling::Wrap::REPEAT;
    tile.wrap_v_         = TextureSampling::Wrap::MIRRORED_REPEAT;
    auto point           = tile;
    point.magnification_ = point.minification_ = TextureSampling::Filter::NEAREST;
    const auto image = [](unsigned channel, TextureColorSpace space, TextureSampling sampler) {
        Image data{
            {3, 2},
            std::vector<std::uint8_t>(24, 0)
        };
        for (unsigned i = 0; i < 6; ++i) {
            data.pixels_[4 * i + channel] = std::uint8_t(48 + 39 * i);
            data.pixels_[4 * i + 3]       = 255;
        }
        return std::make_shared<Texture>(std::move(data), space, sampler);
    };
    const auto                                    first = image(0, TextureColorSpace::LINEAR, tile);
    std::array<std::shared_ptr<const Texture>, 7> sources{
        first,
        image(1, TextureColorSpace::LINEAR, point),
        image(2, TextureColorSpace::SRGB, tile),
        image(0, TextureColorSpace::SRGB, point),
        Texture::FromRgba16f({2, 1}, {0, 0x3800, 0, 0x3c00, 0, 0, 0x3400, 0x3c00}, tile),
        Texture::FromRgba16f({1, 1}, {0x3400, 0, 0x3800, 0x3c00}, point),
        first};
    ShaderGraph                 graph;
    std::array<ShaderNodeId, 7> leaves{};
    for (unsigned i = 0; i < sources.size(); ++i) {
        const auto view = Texture::WithCoordinates(
            sources[i],
            {
                .offset_ = {-1.125f + i * 0.071f, -0.95f},
                  .scale_ = {                2.5f,  3.25f}
        });
        leaves[i] = graph.EmissionNode(graph.ImageTexture(view));
    }
    auto sum = leaves.front();
    for (std::size_t i = 1; i < leaves.size(); ++i) {
        sum = graph.AddShader(sum, leaves[i]);
    }
    Scene              scene;
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 4);
    renderer.SetSize(64, 32);
    const auto mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), graph.Compile(sum));
    const auto             all          = renderer.RenderToImage(scene, camera);
    const auto             cameraWeight = graph.LightPath();
    std::vector<glm::vec3> energy(all.pixels_.size() / 4);
    const auto             decode = [](std::uint8_t byte) {
        const float v = byte / 255.f;
        return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    int maximum = 0;
    for (const auto leaf : leaves) {
        mesh->SetMaterial(graph.Compile(leaf));
        const auto direct   = renderer.RenderToImage(scene, camera);
        const auto selected = graph.Compile(graph.MixShader(sum, leaf, cameraWeight));
        Check(
            selected.Standard()->closures_ &&
                selected.Standard()->closures_->leaves_.size() == leaves.size(),
            "The atlas probe lost its shared branches");
        mesh->SetMaterial(selected);
        const auto packed = renderer.RenderToImage(scene, camera);
        for (std::size_t i = 0; i < direct.pixels_.size(); ++i) {
            maximum =
                std::max(maximum, std::abs(int(direct.pixels_[i]) - int(packed.pixels_.at(i))));
            if (i % 4 != 3) {
                energy[i / 4][i % 4] += decode(direct.pixels_[i]);
            }
        }
    }
    float error = 0;
    for (std::size_t i = 0; i < energy.size(); ++i) {
        for (int c = 0; c < 3; ++c) {
            error = std::max(
                error, std::abs(decode(all.pixels_[4 * i + c]) - std::min(1.f, energy[i][c])));
        }
    }
    std::cout << "WebGPU seven image views, six sources, byte max " << maximum
              << ", combined linear max " << error << '\n';
    Check(
        maximum <= 1 && error < 0.015f && renderer.ForwardPipelineBuildCount() == 1,
        "WebGPU atlas filtering, linear sum or PSO reuse failed");
}

/**
 * @brief Time graph edits, cached light maps and moving shadows with synchronous readback.
 * @throws std::runtime_error On a stale image, redundant depth draw or camera PSO rebuild.
 */
void CheckShadowPlayback() {
    /*
     * Move a caster beyond the camera boundary while its shadow crosses
     * two interior receiver points. Both materials change every frame.
     */
    constexpr unsigned kFrames = 120, kWarmup = 12;
    WebGpuRenderer     target{1280, 720, 1};
    target.UseLinearOutput();
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 1024;
    scene.SetHighQualityRendering(true);
    OrthographicCamera camera{-16.f / 9, 16.f / 9, 1, -1, 0.1f, 12.f};
    camera.position_.Set(0, 0, 4);
    const auto key = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 3.f);
    key->position_.Set(6, 0, 4);
    key->cast_shadow_       = true;
    key->shadow_extent_     = 3.f;
    key->shadow_.far_plane_ = 12.f;
    key->shadow_.radius_    = 2.f;
    ShaderGraph graph;
    const auto  blocker = scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(0.625f, 0.625f), graph.Diffuse({1, 1, 1}));
    blocker->cast_shadow_ = true;
    const auto a          = graph.ToonNode();
    /*
     * Keep chromaticity constant across stochastic closure selection. The
     * selected tint times total energy then has a deterministic red value.
     */
    const auto b    = graph.DiffuseNode({0.4f, 0.2f, 0.1f});
    const auto root = graph.MixShader(a, b, 0.5f);
    const auto mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(4, 2), graph.Compile(root));
    mesh->receive_shadow_ = true;

    /*
     * Warm and measured frames use the same four-frame movement cycle.
     * Keep console I/O outside the measured interval.
     */
    using Clock                        = std::chrono::steady_clock;
    const auto                  builds = target.ForwardPipelineBuildCount();
    std::array<double, kFrames> times{};
    double                      first = 0;
    for (unsigned i = 0; i < kFrames + kWarmup; ++i) {
        const auto begin   = Clock::now();
        const bool shifted = (i / 4) % 2 != 0;
        blocker->position_.Set(shifted ? 3.625f : 3.f, 0, 2);
        graph.Set(a, "color", i % 2 ? Color{0.8f, 0.4f, 0.2f} : Color{0.4f, 0.2f, 0.1f});
        mesh->SetMaterial(graph.Compile(root));
        const auto   image = target.RenderToImage(scene, camera);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        if (!i) {
            first = ms;
        }
        if (i >= kWarmup) {
            times[i - kWarmup] = ms;
        }
        const auto red = [&](unsigned x) { return int(image.pixels_[4 * (360 * 1280 + x)]); };
        const int  lit = i % 2 ? 81 : 54;
        if (red(shifted ? 865 : 640) != 0 || std::abs(red(shifted ? 640 : 865) - lit) > 2) {
            throw std::runtime_error(
                "Shadow playback frame " + std::to_string(i) + " returned red " +
                std::to_string(red(640)) + "/" + std::to_string(red(865)));
        }
        Check(
            target.ForwardPipelineBuildCount() == builds && target.ShadowPassCount() == 1 + i / 4,
            "WebGPU shadow playback missed depth or pipeline reuse");
    }
    std::cout << "WebGPU shadows 1280x720 warmup " << kWarmup << " first " << first << " depth "
              << target.ShadowPassCount() << " rebuilds 0\n";
    for (unsigned i = 0; i < kFrames; ++i) {
        std::cout << "Shadow frame " << i << " " << times[i] << "\n";
    }
}

/**
 * @brief Check native WebGPU rendering, row pitch, texture eviction and pipeline reuse.
 * @throws std::runtime_error On invalid pixels or device selection.
 */
void CheckDawn() {
    ShaderGraph graph;
    const auto  power = graph.LightFalloff(0.25f, 4.f);
    Scene       scene;
    const auto  mesh = scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(4, 4),
        graph.Emission({1, 0, 0.25f}, graph.Output(power, "constant")));
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 4);
    WebGpuRenderer renderer{67, 33};
    const auto     frame = renderer.RenderToImage(scene, camera);
    Check(frame.pixels_.size() == 67 * 33 * 4, "Dawn row padding leaked");
    for (std::size_t i = 0; i < frame.pixels_.size(); i += 4) {
        Check(
            std::abs(int(frame.pixels_[i]) - 137) < 3 && frame.pixels_[i + 1] == 0 &&
                std::abs(int(frame.pixels_[i + 2]) - 71) < 3 && frame.pixels_[i + 3] == 255,
            "Dawn color or row pitch mismatch");
    }

    /*
     * The clear color and fragment shader share one transfer choice. Toggle it
     * on a live renderer and verify a complete unaligned readback in both modes.
     */
    renderer.UseLinearOutput();
    renderer.RenderOffscreenAndWait(scene, camera);
    const auto linear = renderer.RenderToImage(scene, camera);
    Scene      background;
    background.background_ = Color{0.25f, 0.f, 0.0625f, 1.f};
    const auto clear       = renderer.RenderToImage(background, camera);
    Check(
        linear.pixels_ == clear.pixels_ && clear.pixels_[0] == 64 && clear.pixels_[2] == 16 &&
            clear.pixels_[3] == 255,
        "Dawn linear output transfer changed fragment or clear colors");
    renderer.UseDisplayOutput();
    Check(
        renderer.RenderToImage(background, camera).pixels_ == frame.pixels_ &&
            renderer.RenderToImage(scene, camera).pixels_ == frame.pixels_ &&
            renderer.ForwardPipelineBuildCount() == 1,
        "Restoring Dawn display output changed the frame or recreated the pipeline");

    /*
     * Exercise both the aligned and padded paths without recompiling WGSL.
     */
    renderer.SetSize(64, 32);
    graph.SetBakeSize({16, 16});
    const auto field = graph.Checker({1, 0, 0}, {0, 1, 0}, 4.f);
    mesh->SetMaterial(graph.Emission(field));
    const auto tiled = renderer.RenderToImage(scene, camera);
    Check(
        tiled.pixels_.size() == 64 * 32 * 4 &&
            tiled.pixels_[4 * (8 * 64 + 16)] != tiled.pixels_[4 * (8 * 64 + 48)],
        "Dawn texture sampling failed");
    renderer.SetSize(67, 33);
    graph.Set(power, "smooth", 2.f);
    mesh->SetMaterial(graph.Emission({1, 0, 0.25f}, graph.Math("ADD", power, 0.f)));
    const auto restored = renderer.RenderToImage(scene, camera);
    Check(
        restored.pixels_ == frame.pixels_ && renderer.ForwardPipelineBuildCount() == 1,
        "Dawn resize changed forward response or rebuilt the pipeline");
    const auto sum  = graph.Sum(graph.Facing(), graph.Fresnel(2.f));
    const auto gain = graph.Multiply(graph.Multiply(sum, sum), 20.25f);
    mesh->SetMaterial(graph.Emission({1, 0, 0.25f}, gain));
    const auto dynamic = renderer.RenderToImage(scene, camera);
    Check(
        dynamic.pixels_ == frame.pixels_, "Dawn dynamic material disagrees with constant emitter");
    graph.Set(gain, "b", 40.5f);
    mesh->SetMaterial(graph.Compile());
    const auto brighter = renderer.RenderToImage(scene, camera);
    Check(
        brighter.pixels_[0] > 180 && renderer.ForwardPipelineBuildCount() == 1,
        "Dawn material edit lost a parameter or rebuilt the pipeline");
    CheckDawnClosureImages(renderer);
    const auto builds     = renderer.ForwardPipelineBuildCount();
    const auto readShadow = [&](const Scene& stage, const Camera& view) {
        const auto pixels = renderer.RenderToImage(stage, view);
        return std::array<int, 2>{
            pixels.pixels_[4 * (16 * 32 + 16)], pixels.pixels_[4 * (16 * 32 + 26)]};
    };
    Check(
        CheckWebGpuShadows(renderer, readShadow) && renderer.ForwardPipelineBuildCount() == builds,
        "Dawn shadow cache or pipeline mismatch");
    std::cout << "Verified native WebGPU raster on " << renderer.GetDriverName()
              << " pipeline builds " << renderer.ForwardPipelineBuildCount() << '\n';
    CheckTraceImages(TraceBackend::WEBGPU_COMPUTE);
    CheckImageGrid(TraceBackend::WEBGPU_COMPUTE);
    CheckFalloff(TraceBackend::WEBGPU_COMPUTE);
    CheckLightPath(TraceBackend::WEBGPU_COMPUTE);
}
#endif

/**
 * @brief Check concise material declarations, output reuse and angular evaluation at real hits.
 * @param backend Integration device under test.
 * @param executable Optional Blender host for full-image comparisons.
 * @throws std::runtime_error For a wrong color, unexpected bake or stale material snapshot.
 */
void CheckAngular(TraceBackend backend, const std::filesystem::path& executable = {}) {
    ShaderGraph graph;
    const auto  edge  = graph.Facing();
    const auto  tint  = graph.Mix({1, 0, 0}, {0, 0, 1}, edge);
    const auto  paint = graph.Principled(tint, edge, graph.Fresnel());
    Check(
        paint.Standard() && paint.Standard()->view_response_ && !paint.map_ &&
            !paint.Standard()->metallic_roughness_map_,
        "Angular signals became UV maps");
    Reject([&] { (void)graph.Bake(edge.first, edge.second); });
    const auto scalar = graph.Add(
        NodeKind::MIX,
        {
            {"factor",  edge},
            {     "a", 0.25f},
            {     "b", 0.75f}
    });
    const auto  blended = graph.Principled({1, 1, 1}, ShaderLink{scalar, "value"});
    const auto& binding = *blended.Standard()->view_response_;
    const auto  roughness =
        binding.Evaluate(Detail::ViewResponse::ROUGHNESS, {0, 0, 1}, {0, 0, 1}, true, 1.f);
    Check(std::abs(roughness.x - 0.25f) < 1.e-6f, "Scalar mix lost the angular factor");
    const auto split = graph.Add(NodeKind::LAYER_WEIGHT);
    const auto both =
        graph.Principled({1, 1, 1}, ShaderLink{split, "facing"}, ShaderLink{split, "fresnel"});
    const auto& pair = *both.Standard()->view_response_;
    const auto  metal =
        pair.Evaluate(Detail::ViewResponse::METALNESS, {0, 0, 1}, {0, 0, 1}, true, 1.f);
    Check(
        pair.Active(Detail::ViewResponse::ROUGHNESS) && std::abs(metal.x - 1.f / 9) < 1.e-6f,
        "Layer Weight outputs overwrote one another");
    ShaderGraph other;
    Reject([&] { (void)other.Emission(tint); });

    /*
     * These constructors must use the same graph compiler even when the inputs
     * are constants, linked textures or procedural subgraphs.
     */
    const auto noise = graph.Noise(4);
    graph.SetBakeSize({8, 8});
    const auto ramp = graph.Ramp(
        noise,
        {
            {0, {0, 0, 1}},
            {1, {1, 0, 0}}
    });
    const auto stone = graph.Principled(ramp, noise);
    Check(stone.map_ && stone.Standard()->metallic_roughness_map_, "Missing procedural bindings");
    const auto tile  = graph.Checker({0, 1, 0}, {1, 0, 0});
    const auto image = graph.Diffuse(graph.ImageTexture(graph.Diffuse(tile).map_));
    Check(image.map_ && graph.Glass({1, 1, 1}).Transmissive(), "Missing image or glass binding");

    /*
     * The same immutable emitter is observed at normal incidence and at sixty degrees.
     * Its UV coordinates stay fixed at the center, so a UV bake cannot pass this test.
     */
    auto renderer = Host();
    renderer.SetSize(16, 16);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;
    Scene              scene;
    OrthographicCamera camera;
    const auto         mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(6, 6), graph.Emission(tint));
    const auto sample = [&](glm::vec3 eye) {
        camera.position_.Set(eye);
        camera.LookAt(0, 0, 0);
        const auto result = renderer.Render(scene, camera);
        Check(bool(result), result.error_);
        Check(result.backend_ == backend, "Unexpected angular device fallback");
        if (!executable.empty()) {
            /*
             * Compare all channels on the full 16 by 16 emitter, including the
             * oblique and interior camera poses. No tonemapping or pixel masking.
             */
            CheckReferenceFrame(
                result,
                Detail::RenderCycles(scene, camera, renderer.options_, executable),
                "Angular");
        }
        return result.linear_pixels_[8 * 16 + 8];
    };
    const auto front = sample({0, 0, 4});
    const auto side  = sample({std::sqrt(12.f), 0, 2});
    Check(
        std::abs(front.r_ - 1) < 1.e-4f && front.b_ < 1.e-4f && std::abs(side.r_ - 0.5f) < 1.e-4f &&
            std::abs(side.b_ - 0.5f) < 1.e-4f,
        "Angular mix did not follow the camera");
    const auto fresnel = graph.Fresnel(1.5f);
    const auto old     = graph.Emission(fresnel);
    graph.Set(fresnel, "ior", 2.f);
    mesh->SetMaterial(old);
    const auto reflection = sample({0, 0, 4});
    const auto internal   = sample({std::sqrt(12.f), 0, -2});
    mesh->SetMaterial(graph.Compile());
    const auto changed = sample({0, 0, 4});
    Check(
        std::abs(reflection.r_ - 0.04f) < 1.e-4f && std::abs(internal.r_ - 1) < 1.e-4f &&
            std::abs(changed.r_ - 1.f / 9) < 1.e-4f,
        "Fresnel reflection, internal reflection or snapshot isolation failed");
    /*
     * Reuse the sum twice. The two boundary nodes, sum, square and scale
     * should produce exactly five instructions, including on a GPU hit.
     */
    ShaderGraph layers;
    const auto  sum     = layers.Sum(layers.Facing(), layers.Fresnel());
    const auto  square  = layers.Multiply(sum, sum);
    const auto  gain    = layers.Multiply(square, 0.5f);
    const auto  coating = layers.Emission({1, 0.5f, 0.25f}, gain);
    const auto& program =
        coating.Standard()->view_response_->programs_[Detail::ViewResponse::EMISSION];
    Check(
        program && program->Rows().size() == 5 && !coating.map_,
        "Shared angular branch was duplicated or baked");
    layers.Set(gain, "b", 0.25f);
    mesh->SetMaterial(coating);
    const auto straight = sample({0, 0, 4});
    const auto rim      = sample({std::sqrt(12.f), 0, 2});
    mesh->SetMaterial(layers.Compile());
    const auto      dim      = sample({std::sqrt(12.f), 0, 2});
    constexpr float kOblique = 0.5f + 0.08918671f;
    Check(
        std::abs(straight.r_ - 0.0008f) < 1.e-5f &&
            std::abs(rim.r_ - 0.5f * kOblique * kOblique) < 1.e-4f &&
            std::abs(dim.r_ * 2 - rim.r_) < 1.e-5f,
        "Angular graph composition or snapshot failed");

    /*
     * The forward variant should fold Light Falloff and keep the incidence term.
     * A ray of length four instead scales constant falloff by sixteen.
     */
    const auto falloff = layers.LightFalloff(1.f);
    const auto mixed =
        layers.Emission({1, 1, 1}, layers.Multiply(sum, layers.Output(falloff, "constant")));
    Check(
        mixed.ForwardGraph() && mixed.ForwardGraph()->Standard()->view_response_ &&
            mixed.ForwardGraph()->Standard()->view_response_->HasPrograms(),
        "Forward specialization lost the angular expression");
    mesh->SetMaterial(mixed);
    const auto bothSignals = sample({0, 0, 4 + camera.NearPlane()});
    Check(std::abs(bothSignals.r_ - 0.64f) < 0.0001f, "Distance and incidence did not compose");
    /*
     * All three operands alias a single producer. Ignore a connected texture on
     * an inactive socket, and recycle the lane only after all three reads.
     */
    const auto  wave  = layers.Math("SINE", sum, layers.Noise(2.f), falloff);
    const auto  fused = layers.Math("MULTIPLY_ADD", wave, wave, wave);
    const auto  lobe  = layers.Emission(fused);
    const auto& curve = lobe.Standard()->view_response_->programs_[Detail::ViewResponse::EMISSION];
    Check(curve && curve->Rows().size() == 5 && !lobe.map_, "Inactive Math input leaked into SVM");
    mesh->SetMaterial(lobe);
    const auto  signal = sample({std::sqrt(12.f), 0, 2});
    const float sine   = std::sin(kOblique);
    Check(std::abs(signal.r_ - (sine * sine + sine)) < 1.e-4f, "Ternary aliasing failed");
    /*
     * A view-dependent IOR feeds a second incidence operation. Check the
     * original camera-facing formula and then combine it with a spatial map.
     */
    ShaderGraph nested;
    const auto  angle          = nested.Facing();
    const auto  eta            = nested.Sum(1.5f, angle);
    const auto  reflectionGain = nested.Fresnel(eta);
    const auto  secondary      = nested.Facing(nested.Multiply(angle, 0.5f));
    const auto  incident       = nested.Rgb(reflectionGain, secondary, angle);
    mesh->SetMaterial(nested.Emission(incident));
    const auto resolved = sample({std::sqrt(12.f), 0, 2});
    Check(
        std::abs(resolved.r_ - Detail::ShaderProgram::Incidence(2.f, 0.5f, true)) < 1.e-4f &&
            std::abs(resolved.g_ - (1.f - std::sqrt(0.5f))) < 1.e-4f &&
            std::abs(resolved.b_ - 0.5f) < 1.e-4f,
        "Nested incidence controls lost the camera");

    const auto checks   = nested.Checker({0.2f, 0.4f, 0.6f}, {0.2f, 0.4f, 0.6f}, 2.f);
    const auto colored  = nested.VectorMath("MULTIPLY", checks, incident);
    const auto textured = nested.Emission(colored);
    Check(
        textured.Standard()->view_response_ && textured.Standard()->emissive_map_,
        "A spatial factor replaced its angular program or lost its texture");
    mesh->SetMaterial(textured);
    const auto striped = sample({std::sqrt(12.f), 0, 2});
    Check(
        std::abs(striped.r_ - 0.2f * resolved.r_) < 1.e-4f &&
            std::abs(striped.g_ - 0.4f * resolved.g_) < 1.e-4f &&
            std::abs(striped.b_ - 0.6f * resolved.b_) < 1.e-4f,
        "Texture and view program multiplication changed a component");

    /*
     * Camera-dependent updates reuse an independently baked UV signal.
     */
    nested.SetBakeSize({16, 16});
    const auto fieldSignal = nested.Noise(3.f);
    const auto factor      = nested.Multiply(fieldSignal, reflectionGain);
    const auto before      = nested.Emission({1, 1, 1}, factor);
    nested.Set(eta, "value", 1.3f);
    const auto after = nested.Compile();
    Check(
        before.Standard()->emissive_map_ &&
            before.Standard()->emissive_map_ == after.Standard()->emissive_map_ &&
            after.Standard()->view_response_->HasPrograms(),
        "A view edit rebuilt the UV signal");
    std::cout << "Angular hits " << int(backend) << " front " << reflection.r_ << " internal "
              << internal.r_ << " updated " << changed.r_ << '\n';
}

/**
 * @brief Declare a UV material with a shared color ramp, packed controls and height detail.
 * @return Independently owned material suitable for any rendering backend.
 * @throws std::runtime_error If publication changed a prior snapshot or lost a channel.
 */
MeshMaterial Procedural() {
    ShaderGraph graph;
    graph.SetBakeSize({64, 64});
    const auto uv       = graph.Add(NodeKind::COORDINATES);
    const auto gradient = graph.Add(
        NodeKind::GRADIENT,
        {
            {"vector", ShaderLink{uv, "uv"}}
    });
    const auto math = graph.Add(
        NodeKind::MATH,
        {
            {"operation",                    "MULTIPLY"},
            {        "b",                           1.f},
            {    "value", ShaderLink{gradient, "value"}}
    });
    const auto ramp = graph.Add(
        NodeKind::COLOR_RAMP,
        {
            {"factor", ShaderLink{math, "value"}}
    });
    constexpr std::array kStops{
        RampStop{0, {1, 0, 0}},
        RampStop{1, {0, 0, 1}}
    };
    graph.SetRamp(ramp, kStops);
    const auto noise = graph.Add(
        NodeKind::NOISE,
        {
            {"scale", 4.f}
    });
    const auto bump = graph.Add(
        NodeKind::BUMP,
        {
            {"height", ShaderLink{noise, "value"}}
    });
    const auto bsdf = graph.Add(
        NodeKind::PRINCIPLED,
        {
            {       "baseColor",  ShaderLink{ramp, "color"}},
            {   "emissionColor",  ShaderLink{ramp, "color"}},
            {"emissionStrength",                       0.7f},
            {       "metalness",  ShaderLink{math, "value"}},
            {       "roughness",  ShaderLink{math, "value"}},
            {          "normal", ShaderLink{bump, "normal"}}
    });
    auto        material = graph.Compile(bsdf);
    const auto* surface  = material.Standard();
    Check(
        surface && material.map_ && surface->emissive_map_ == material.map_ &&
            surface->metallic_roughness_map_ && surface->normal_map_,
        "Missing or redundant texture");
    const auto& packed = surface->metallic_roughness_map_->GetImage().pixels_;
    Check(
        packed.size() == 64 * 64 * 4 && packed[1] == 2 && packed[2] == 2 && packed[253] == 253 &&
            packed[254] == 253,
        "Incorrect roughness or metallic channel");
    const auto preview = graph.Bake(ramp, "color", {64, 64});
    Check(preview->GetImage().pixels_ == material.map_->GetImage().pixels_, "Inconsistent preview");
    const auto count = graph.Get(math).consumers_;
    Reject([&] {
        (void)graph.Add(
            NodeKind::CLAMP,
            {
                {"value", ShaderLink{math, "value"}},
                {"value",                       1.f}
        });
    });
    Reject([&] { graph.SetRamp(ramp, std::array{kStops[1], kStops[0]}); });
    Reject([&] { (void)graph.Bake(math, "value", {-1, 2}); });
    Check(
        graph.Get(math).consumers_ == count &&
            graph.Compile(bsdf).shader_program_ == material.shader_program_,
        "Rejected declaration changed published graph");
    graph.SetRamp(
        ramp,
        std::array{
            RampStop{0, {0, 1, 0}},
            kStops[1]
    });
    Check(
        graph.Compile().map_->GetImage().pixels_[1] == 253 &&
            material.map_->GetImage().pixels_[1] == 0,
        "Revision mutated an existing material");
    return material;
}

/**
 * @brief Verify spatial masks in compatible closure mixtures and coverage maps.
 * @throws std::runtime_error For lost energy, alpha or closure connections.
 */
void CheckMasks() {
    ShaderGraph graph;
    graph.SetBakeSize({8, 4});
    const auto gradient = graph.Add(NodeKind::GRADIENT);
    const auto red      = graph.Add(
        NodeKind::EMISSION,
        {
            {   "color", Color{1, 0, 0}},
            {"strength",            4.f}
    });
    const auto blue = graph.Add(
        NodeKind::EMISSION,
        {
            {   "color", Color{0, 0, 1}},
            {"strength",            2.f}
    });
    const auto mix = graph.Add(
        NodeKind::MIX_SURFACE,
        {
            {"factor", ShaderLink{gradient, "value"}},
            { "first",    ShaderLink{red, "surface"}},
            {"second",   ShaderLink{blue, "surface"}}
    });
    const auto  material = graph.Compile(mix);
    const auto& surface  = *material.Standard();
    Check(
        surface.emissive_map_ && surface.emissive_.r_ == 4 && surface.emissive_.b_ == 2 &&
            surface.emissive_map_->GetImage().pixels_[0] == 239 &&
            surface.emissive_map_->GetImage().pixels_[2] == 16,
        "Masked HDR layers");
    const auto bsdf = graph.Add(
        NodeKind::PRINCIPLED,
        {
            {  "opacity", ShaderLink{gradient, "value"}},
            {"baseColor", ShaderLink{gradient, "value"}}
    });
    const auto masked = graph.Compile(bsdf);
    Check(
        masked.Transparent() && masked.map_ && masked.map_->GetImage().pixels_[0] == 16 &&
            masked.map_->GetImage().pixels_[3] == 16,
        "Incorrect packed coverage");
}

/**
 * @brief Measure normals using direct radiance from an oblique directional light.
 * @param backend Required device. A fallback cannot validate the shader.
 * @param executable Optional trusted Blender installation for an external reference.
 * @throws std::runtime_error If a graph edit rebakes a height map or changes the expected response.
 */
void CheckGraphNormals(TraceBackend backend, const std::filesystem::path& executable) {
    /*
     * A linear U ramp rises by one over the entire two-unit plane.
     */
    ShaderGraph graph;
    graph.SetBakeSize({16, 16});
    const auto uv   = graph.Add(NodeKind::UV_MAP);
    const auto ramp = graph.Add(
        NodeKind::GRADIENT,
        {
            {"vector", ShaderLink{uv, "uv"}}
    });
    const auto relief = graph.Bump(ShaderLink{ramp, "value"}, 0.4f);
    const auto layer  = graph.Diffuse(0.8f, 0.f, relief);
    const auto slopes = layer.Standard()->normal_map_;
    Check(slopes != nullptr, "Missing bump derivatives");

    /*
     * The camera looks down -Z. Keep every tested pixel away from the mesh boundary.
     */
    Scene      scene;
    const auto mesh  = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), layer);
    const auto sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    const auto light = glm::normalize(glm::vec3{0.5f, 0.35f, 1.f});
    sun->position_.Set(light);
    OrthographicCamera camera{-0.5f, 0.5f, 0.5f, -0.5f};
    camera.position_.Set(0, 0, 4);
    auto renderer = Host();
    renderer.SetSize(8, 8);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;

    /*
     * Evaluate the analytic GGX masking term independently from the device code.
     */
    const auto measure = [&](glm::vec3 normal) {
        const auto frame = renderer.Render(scene, camera);
        Check(bool(frame), frame.error_);
        Check(
            frame.backend_ == backend && frame.gpu_integration_ == (backend != TraceBackend::CPU),
            "Unexpected graph normal device fallback");
        const float slope2 = (normal.x * normal.x + normal.y * normal.y) / (normal.z * normal.z);
        const float masking =
            2.f / (1.f + std::sqrt(1.f + std::min(1.f, slope2 / 8.f) * (0.25f + 0.1225f)));
        const float reference =
            1.6f * glm::dot(light, normal) * masking / std::numbers::pi_v<float>;
        const float measured = frame.linear_pixels_.at(36).r_;
        if (std::abs(measured - reference) > 1.e-4f) {
            std::cerr << "Normal light " << measured << " expected " << reference << '\n';
        }
        Check(std::abs(measured - reference) <= 1.e-4f, "Graph normal response differs from slope");
        if (!executable.empty()) {
            /*
             * Use the original node graph, including DirectX convention and invert.
             */
            CheckReferenceFrame(
                frame,
                Detail::RenderCycles(scene, camera, renderer.options_, executable),
                "Normal");
        }
    };
    const glm::vec3 flat{0, 0, 1};
    measure(glm::normalize(glm::vec3{-0.2f, 0, 1}));
    mesh->scale_.Set(2, 1, 1);
    measure(glm::normalize(glm::vec3{-0.1f, 0, 1}));

    /*
     * Neither normal strength nor signed world distance affects the cached UV slopes.
     */
    graph.Set(relief, "distance", 0.8f);
    graph.Set(relief, "strength", 0.5f);
    graph.Set(relief, "invert", true);
    const auto revised = graph.Compile();
    Check(
        revised.Standard()->normal_map_ == slopes,
        "Bump parameter edit replaced shared derivatives");
    mesh->SetMaterial(revised);
    measure(glm::normalize(flat + glm::normalize(glm::vec3{0.2f, 0, 1})));
    graph.Set(relief, "strength", 0.f);
    mesh->SetMaterial(graph.Compile());
    measure(flat);

    /*
     * The compact plane starts V at its top edge, so its positive bitangent
     * points along negative world Y. The DirectX convention reverses it.
     */
    mesh->scale_.Set(1, 1, 1);
    const auto image = graph.ImageTexture(std::make_shared<Texture>(
        Image{
            {1, 1},
            {190, 176, 215, 255}
    },
        TextureColorSpace::LINEAR));
    for (const bool directX : {false, true}) {
        const auto mapped = graph.NormalMap(image, 0.5f, directX);
        mesh->SetMaterial(graph.Diffuse(0.8f, 0.f, mapped));
        measure(glm::normalize(glm::vec3{62.5f, directX ? 48.5f : -48.5f, 215.f}));
    }
}

/**
 * @brief Validate immutable HDR and signed textures before and after a W edit.
 * @param backend Selected path integration device.
 * @throws std::runtime_error For clipped values, stale texture data or an inactive coordinate.
 */
void CheckNoise(TraceBackend backend) {
    /*
     * Two is the baseline height for one terrain octave. Clamping a
     * single channel to normalized texture range would lose its variations.
     */
    ShaderGraph graph;
    graph.SetBakeSize({31, 27});
    const auto field = graph.Noise4D(0.23f, 3.f, 0.f);
    graph.Set(field, "fractal", "HETERO_TERRAIN");
    graph.Set(field, "offset", 2.f);
    const auto original = graph.Emission(field);
    const auto map      = original.Standard()->emissive_map_;
    Check(map && map->IsRgba16f(), "Missing floating point texture for a terrain layer");
    graph.Set(field, "w", 0.79f);
    const auto next = graph.Compile().Standard()->emissive_map_;
    Check(
        next && next != map && !std::ranges::equal(map->PixelBytes(), next->PixelBytes()),
        "Frozen terrain map did not survive the time edit");
    graph.Set(field, "dimensions", "1D");
    Check(!graph.Compile().Standard()->emissive_map_, "Inactive 1D vector forced a spatial bake");
    graph.Set(field, "dimensions", "4D");
    graph.Set(field, "fractal", "FBM");
    graph.Set(field, "normalize", false);
    const auto signedMap = graph.Compile().Standard()->emissive_map_;
    Check(signedMap && signedMap->IsRgba16f(), "Signed fBM used a normalized texture");
    bool negative = false, positive = false;
    for (int y = 0; y < 27; ++y) {
        for (int x = 0; x < 31; ++x) {
            const auto value =
                Detail::SampleMaterialTexture(*signedMap, {(x + 0.5f) / 31, (y + 0.5f) / 27}).r;
            negative |= value < -0.05f;
            positive |= value > 0.05f;
        }
    }
    Check(negative && positive, "Noise lost a sign during baking or sampling");

    /*
     * Trace the earlier snapshot with the same camera and jitter for
     * both frames. A W edit must reach the active device texture.
     */
    Scene      scene;
    const auto mesh = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(3, 3), original);
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 3);
    auto renderer = Host();
    renderer.SetSize(16, 16);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;
    const auto frame           = renderer.Render(scene, camera);
    Check(bool(frame) && frame.backend_ == backend, frame.error_);
    graph.Set(field, "fractal", "HETERO_TERRAIN");
    mesh->SetMaterial(graph.Compile());
    const auto updated = renderer.Render(scene, camera);
    Check(bool(updated) && updated.backend_ == backend, updated.error_);
    float delta = 0.f;
    for (std::size_t i = 0; i < frame.linear_pixels_.size(); ++i) {
        const float first = frame.linear_pixels_[i].r_, second = updated.linear_pixels_.at(i).r_;
        Check(
            first > 1.f && first < 3.f && second > 1.f && second < 3.f,
            "Terrain clipped during tracing");
        delta = std::max(delta, std::abs(first - second));
    }
    Check(delta > 0.15f, "Frozen trace texture after a time edit");
    std::cout << "4D terrain device " << int(backend) << " max change " << delta << '\n';
}

/**
 * @brief Exercise socket activation, map invalidation and a frozen cellular texture on device.
 * @param backend Explicit integrator to test without fallback.
 * @throws std::runtime_error For an unavailable output, stale map or incorrect textured draw.
 */
void CheckCellular(TraceBackend backend) {
    /*
     * Keep the radial link while toggling to the W-only field. This must
     * neither bake a texture nor let a hidden edge bypass cycle checks.
     */
    ShaderGraph graph;
    graph.SetBakeSize({31, 29});
    const auto sector = graph.RadialTiling(6.5f, 0.35f, true);
    const auto cells  = graph.Voronoi(4.f, 0.9f, sector);
    const auto color  = graph.Output(cells, "color");
    Reject([&] { (void)graph.Output(cells, "typo"); });
    graph.Set(cells, "dimensions", "1D");
    graph.Set(cells, "w", 0.37f);
    Reject([&] { (void)graph.Output(cells, "position"); });
    const auto solid = graph.Emission(color);
    Check(!solid.Standard()->emissive_map_, "Inactive vector forced a 1D texture bake");
    Reject([&] { graph.Connect(cells.first, "value", sector.first, "sides"); });
    Reject([&] { (void)graph.Bake(cells.first, "position", {2, 2}); });

    /*
     * Restore the original radial link without reconnecting it. All
     * consumers see the same immutable snapshot until the field changes.
     */
    graph.Set(cells, "dimensions", "2D");
    const auto original = graph.Compile();
    const auto map      = original.Standard()->emissive_map_;
    Check(map && graph.Compile().Standard()->emissive_map_ == map, "Missing reusable cellular map");
    graph.Set(sector, "sides", 5.f);
    Check(graph.Compile().Standard()->emissive_map_ != map, "Stale radial transform");
    graph.Set(cells, "feature", "DISTANCE_TO_EDGE");
    Reject([&] { (void)graph.Compile(); });
    graph.Set(cells, "feature", "N_SPHERE_RADIUS");
    Reject([&] { (void)graph.Bake(cells.first, "value", {2, 2}); });
    Check(bool(graph.Bake(cells.first, "radius", {2, 2})), "Missing radius output");

    /*
     * Render the earlier material after the pooled graph changed modes.
     * A constant, missing or entirely clipped texture cannot pass.
     */
    Scene scene;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(3, 3), original);
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 3);
    auto renderer = Host();
    renderer.SetSize(16, 16);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;
    const auto frame           = renderer.Render(scene, camera);
    Check(bool(frame), frame.error_);
    float low = 1.f, high = 0.f;
    for (const auto& pixel : frame.linear_pixels_) {
        Check(pixel.r_ >= 0.f && pixel.r_ <= 1.001f, "Invalid cellular radiance");
        low  = std::min(low, pixel.r_);
        high = std::max(high, pixel.r_);
    }
    Check(frame.backend_ == backend && high - low > 0.3f, "Missing spatial cellular emission");
}

/**
 * @brief Keep warm radiance above one through graph caches, layers and device maps.
 * @param backend Explicit integrator to test without fallback.
 * @throws std::runtime_error For a lost HDR channel or invalid immutable snapshot.
 */
void CheckSpectrum(TraceBackend backend) {
    /*
     * An odd pixel count exercises the last half-full device texture record.
     * Every temperature in this range has a red multiplier above three.
     */
    ShaderGraph graph;
    graph.SetBakeSize({17, 13});
    const auto waves       = graph.Gabor(3.f, 2.4f, 0.35f);
    const auto temperature = graph.Remap(waves, 1100.f, 1500.f);
    const auto tint        = graph.Blackbody(temperature);
    const auto heat        = graph.Add(
        NodeKind::EMISSION,
        {
            {"color", tint}
    });
    const auto  original = graph.Compile(heat);
    const auto  map      = original.Standard()->emissive_map_;
    const auto* raster   = original.ForwardGraph();
    Check(
        map && map->IsRgba16f() && raster && raster->Standard()->emissive_map_ != map &&
            raster->Standard()->emissive_map_->IsRgba16f(),
        "Missing spectral texture variant");
    graph.Set(heat, "strength", 0.25f);
    const auto reduced = graph.Compile();
    Check(
        reduced.Standard()->emissive_map_ == map &&
            reduced.ForwardGraph()->Standard()->emissive_map_ ==
                raster->Standard()->emissive_map_ &&
            original.Standard()->emissive_intensity_ == 1.f,
        "Spectral map rebuilt on exposure edit");
    graph.Set(temperature, "toMin", 1300.f);
    Check(graph.Compile().Standard()->emissive_map_ != map, "Stale thermal lookup");

    /*
     * Trace the previously frozen program after the pool has moved on.
     */
    Scene scene;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), original);
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 3);
    auto renderer = Host();
    renderer.SetSize(16, 16);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;
    const auto frame           = renderer.Render(scene, camera);
    Check(bool(frame), frame.error_);
    const auto pixel = frame.linear_pixels_.at(8 * 16 + 8);
    Check(
        frame.backend_ == backend && pixel.r_ > 3 && pixel.r_ < 5.5f && pixel.g_ > 0 &&
            pixel.g_ < 0.6f && pixel.b_ < 0.02f,
        "Clipped spectral emission");
    std::cout << "Thermal emission " << int(backend) << " linear red " << pixel.r_ << '\n';

    /*
     * Reuse the phase of the existing field as a layer mask. Mixing a
     * second emitter must retain the first layer's over-range texels.
     */
    const auto cold = graph.Add(
        NodeKind::EMISSION,
        {
            {"color", graph.Wavelength(470.f)}
    });
    const auto mix = graph.Add(
        NodeKind::MIX_SURFACE,
        {
            {"factor", ShaderLink{waves.first, "phase"}},
            { "first",      ShaderLink{heat, "surface"}},
            {"second",      ShaderLink{cold, "surface"}}
    });
    Check(
        graph.Compile(mix).Standard()->emissive_map_->IsRgba16f(), "Lost spectral layer precision");
    const auto field  = graph.Gabor3D(graph.Uv(), {1, 0, 1});
    const auto volume = graph.Bake(field.first, "intensity", {13, 9});
    Check(volume->PixelBytes().size() == 13 * 9 * 4, "Missing volume signal");
}

/**
 * @brief Trace a graph after releasing its authoring pool.
 * @param backend Expected integration device.
 */
void CheckProcedural(TraceBackend backend) {
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 4);
    const auto mesh = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), Procedural());
    auto       renderer = Host();
    renderer.SetSize(32, 32);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;
    const auto frame           = renderer.Render(scene, camera);
    Check(bool(frame), frame.error_);
    const auto left = frame.linear_pixels_[16 * 32 + 5], right = frame.linear_pixels_[16 * 32 + 26];
    Check(
        frame.backend_ == backend && left.r_ > 0.5f && left.b_ < 0.2f && right.r_ < 0.2f &&
            right.b_ > 0.5f,
        "Missing procedural emission gradient");
}

/**
 * @brief Load and animate a real skinned glTF with a simultaneous morph channel.
 */
void CheckModel() {
    const auto path  = std::filesystem::path{NXR_RENDER_ASSETS};
    const auto asset = ModelLoader{}.Load(path / "gltf-animation-blend.gltf");
    Scene      scene;
    scene.Add(asset.scene_);
    const auto  meshes = asset.MorphMeshes();
    const auto* joint  = scene.GetObjectByName("Joint");
    Check(meshes.size() == 1 && meshes.front()->skin_ && joint, "Missing skeletal binding");
    const auto&        weights = meshes.front()->GetMorphWeights();
    const auto         rest    = weights->Values()[0];
    OrthographicCamera camera{-2, 2, 1.5f, -1.5f, 0.1f, 16};
    camera.position_.Set(0, 0, 4);
    const auto renderer = Host();
    const auto before   = renderer.Render(scene, camera);

    /*
     * A later capture must see both the changed skin palette and the new morph pose.
     */
    AnimationMixer mixer;
    mixer.ClipAction(asset.FindAnimation("Idle")).Play();
    mixer.Update(0.5);
    const auto after = renderer.Render(scene, camera);
    Check(
        before && after && joint->position_.x_ != 0 && weights->Values()[0] != rest &&
            before.image_.pixels_ != after.image_.pixels_,
        "Animation did not reach ray geometry");
    const auto shapes = GLTFLoader{}.Load(path / "gltf-morph.gltf");
    Check(shapes.SetMorphWeight("Move", 0.6f) > 0, "Named blend shape was not found");
}

/**
 * @brief Check generated tangents, rotated lobes and graph replacement under a delta sun.
 * @param backend Required device for each draw.
 * @param executable Optional Blender executable for the independent scene reconstruction.
 * @throws std::runtime_error On incorrect highlights, stale graph state or device fallback.
 */
void CheckAnisotropy(TraceBackend backend, const std::filesystem::path& executable) {
    ShaderGraph graph;
    Scene       scene;
    const Color tint{0.8f, 0.65f, 0.12f};
    const auto  metal = graph.MetallicNode(tint, 0.8f, tint);
    const auto  mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(8, 8), graph.Compile(metal));
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    sun->position_.Set(0.5f, 0.35f, 1.f);

    /*
     * Magnify an off-center region of the same sheet throughout the edits.
     * The tangent varies across the image without a singularity in the frame.
     */
    OrthographicCamera camera{-0.01f, 0.01f, 0.01f, -0.01f};
    camera.position_.Set(2.f, 0.5f, 3.f);
    auto renderer = Host();
    renderer.SetSize(8, 8);
    renderer.SetSampling(128, 0);
    renderer.options_.backend_ = backend;
    const auto draw            = [&](const MeshMaterial& material,
                          std::string_view    label,
                          bool                cycles = true) {
        mesh->SetMaterial(material);
        const auto frame = renderer.Render(scene, camera);
        Check(bool(frame), frame.error_);
        Check(
            frame.backend_ == backend && frame.gpu_integration_ == (backend != TraceBackend::CPU),
            "Anisotropic graph fell back to another device");
        if (cycles && !executable.empty()) {
            CheckReferenceFrame(
                frame, Detail::RenderCycles(scene, camera, renderer.options_, executable), label);
        }
        if (backend != TraceBackend::CPU) {
            auto host              = Host();
            host.options_          = renderer.options_;
            host.options_.backend_ = TraceBackend::CPU;
            CheckReferenceFrame(frame, host.Render(scene, camera), label, "CPU");
        }
        return frame.linear_pixels_.at(36).r_;
    };

    const auto smooth  = graph.Compile(metal);
    const auto initial = draw(smooth, "Isotropic metal");
    graph.Set(metal, "anisotropy", 0.8f);
    const auto brushed = graph.Compile(metal);
    const auto aligned = draw(brushed, "Anisotropic metal");
    graph.Set(metal, "rotation", 0.25f);
    const auto crossed = draw(graph.Compile(metal), "Rotated metal");
    Check(std::abs(aligned - crossed) > 0.02f, "Quarter turn left the highlight unchanged");

    const auto glossy = graph.GlossyNode(tint, 0.58f);
    graph.Set(glossy, "stretch", 0.45f);
    graph.Set(glossy, "rotation", 0.125f);
    const auto positive = draw(graph.Compile(glossy), "Positive glossy stretch");
    graph.Set(glossy, "stretch", -0.45f);
    const auto negative = draw(graph.Compile(glossy), "Negative glossy stretch");
    Check(std::abs(positive - negative) > 0.02f, "Glossy stretch sign was lost");

    const auto base = graph.PrincipledNode(tint, 0.62f, 0.6f);
    graph.Set(base, "anisotropy", 0.72f);
    graph.Set(base, "anisotropyRotation", 0.17f);
    draw(graph.Compile(base), "Anisotropic Principled");
    const auto conductor = graph.ConductorNode({0.27f, 0.68f, 1.32f}, {3.61f, 2.62f, 2.29f}, 0.72f);
    graph.Set(conductor, "anisotropy", 0.9f);
    graph.Set(conductor, "rotation", 0.08f);
    graph.SetProperty(conductor, "distribution", "GGX");
    draw(graph.Compile(conductor), "Single scatter conductor");
    draw(graph.Compile(graph.MixShader(glossy, metal, 0.375f)), "Two anisotropic lobes");

    /*
     * Imported materials store a tangent-space direction in RG and a strength
     * multiplier in B. The glTF convention differs from the Blender graph.
     * A half-float texel encodes an exact quarter turn at 75% strength.
     */
    MeshStandardMaterial imported;
    imported.color_               = tint;
    imported.metalness_           = 1.f;
    imported.roughness_           = 0.52f;
    imported.anisotropy_          = 0.6f;
    imported.anisotropy_rotation_ = std::numbers::pi_v<float> * 0.5f;
    const auto uniform            = draw(MeshMaterial{imported}, "Uniform glTF direction", false);
    imported.anisotropy_          = 0.8f;
    imported.anisotropy_rotation_ = 0.f;
    imported.anisotropy_map_      = Texture::FromRgba16f({1, 1}, {0x3800, 0x3c00, 0x3a00, 0x3c00});
    const MeshMaterial mapped{std::move(imported)};
    Check(
        std::abs(draw(mapped, "Mapped glTF direction", false) - uniform) < 1.e-5f,
        "Anisotropy texture rotation or strength was lost");
    renderer.options_.allow_bindless_ = false;
    Check(
        std::abs(draw(mapped, "Packed glTF direction", false) - uniform) < 1.e-5f,
        "Anisotropy texture changed in packed storage");

    Check(draw(brushed, "Restored brushed metal") == aligned, "Published tangent state changed");
    Check(
        draw(smooth, "Restored isotropic metal") == initial, "Tangent state survived replacement");
}

/**
 * @brief Invert Snell's law to check visible slopes independently of the BSDF sampler.
 * @throws std::runtime_error For a biased normal-incidence slope, invalid PDF or reflected energy.
 */
void CheckRefractionSampling() {
    Detail::TraceSurface surface;
    const glm::vec3      normal{0, 0, 1};
    surface.normal_         = normal;
    surface.geometric_      = normal;
    surface.color_          = {0.6f, 0.3f, 0.8f};
    surface.transmission_   = 1;
    surface.tint_interface_ = true;
    surface.ior_            = 1.45f;
    for (const auto kind :
         {MicrofacetModel::REFRACTION_BECKMANN, MicrofacetModel::REFRACTION_GGX}) {
        surface.microfacet_ = kind;
        surface.front_      = true;
        surface.roughness_  = 0.72f;
        const float alpha   = surface.roughness_ * surface.roughness_;
        for (int i = 0; i < 64; ++i) {
            const float u      = (i + 0.5f) / 64;
            const auto  sample = Detail::SampleTraceDielectric(surface, normal, {u, 1 - u, u});
            const auto  ray    = sample.direction_;
            Check(
                !sample.delta_ && ray.z < 0 && std::abs(glm::length(ray) - 1) < 1.e-5f,
                "Invalid continuous refraction");
            const auto half  = glm::normalize(normal + surface.ior_ * ray);
            const auto slope = glm::dot(glm::vec2{half}, glm::vec2{half}) / (half.z * half.z);
            const auto quantile =
                kind == MicrofacetModel::REFRACTION_BECKMANN ? -std::log1p(-u) : u / (1 - u);
            Check(
                std::abs(slope - alpha * alpha * quantile) < 1.e-5f * (1 + slope),
                "Incorrect visible-normal refraction distribution");
            float      pdf{};
            const auto value = Detail::EvaluateTraceScattering(surface, normal, ray, pdf);
            const auto mask =
                kind == MicrofacetModel::REFRACTION_BECKMANN
                    ? 1.f
                    : 2.f / (1 + std::sqrt(1 + alpha * alpha * (1 / (ray.z * ray.z) - 1)));
            Check(
                pdf > 0 && glm::length(value / pdf - mask * surface.color_) < 1.e-5f,
                "Refraction sampling and direct lighting use different densities");
        }
        surface.front_     = false;
        surface.roughness_ = 0;
        const auto tir     = Detail::SampleTraceDielectric(surface, {0.8f, 0.f, 0.6f}, {});
        Check(
            tir.direction_ == glm::vec3{}, "Total internal reflection leaked into pure refraction");
    }
}

/**
 * @brief Compare the graph closures under direct illumination, without interreflection.
 * @param backend Required device. No software fallback is allowed.
 * @param executable Optional Blender binary used only for external validation.
 * @throws std::runtime_error On a device mismatch or an incorrect scattering response.
 */
void CheckGgx(TraceBackend backend, const std::filesystem::path& executable) {
    CheckRefractionSampling();
    CheckAnisotropy(backend, executable);
    /*
     * Orthographic rays and a delta sun give the same response across the whole frame.
     */
    ShaderGraph graph;
    Scene       scene;
    const Color tint{0.8f, 0.65f, 0.12f};

    /*
     * A single triangle avoids a second coplanar shadow intersection at the quad seam.
     */
    const auto plane = std::make_shared<Geometry>(std::vector<Vertex>{
        {{-8, -8, 0},    {0, 1}, {0, 0, 1}},
        { {8, -8, 0},    {1, 1}, {0, 0, 1}},
        {  {0, 8, 0}, {0.5f, 0}, {0, 0, 1}}
    });
    const auto mesh  = scene.CreateChild<Mesh>(plane, graph.Glossy(tint, 0.8f));
    const auto sun   = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    sun->position_.Set(0.5f, 0.35f, 1);
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 3);
    auto renderer = Host();
    renderer.SetSize(8, 8);
    renderer.SetSampling(1, 0);
    renderer.options_.backend_ = backend;

    /*
     * Compare all native device pixels to the host and the host to the
     * original graph in Blender. A backend fallback invalidates the result.
     */
    const auto measure = [&](std::string_view label) {
        const auto frame = renderer.Render(scene, camera);
        Check(bool(frame), frame.error_);
        Check(
            frame.backend_ == backend && frame.gpu_integration_ == (backend != TraceBackend::CPU),
            "Unexpected microfacet device fallback");
        if (!executable.empty()) {
            CheckReferenceFrame(
                frame, Detail::RenderCycles(scene, camera, renderer.options_, executable), label);
        }
        if (backend != TraceBackend::CPU) {
            auto host = Host();
            host.SetSize(8, 8);
            host.SetSampling(1, 0);
            CheckReferenceFrame(frame, host.Render(scene, camera), label, "CPU");
        }
        return frame.linear_pixels_.at(36).r_;
    };

    /*
     * With a colored reflector the recovered energy increases the red
     * channel. Keep this invariant in tests without an external engine.
     */
    const auto glossy = measure("Glossy multi");
    const auto single = graph.Add(
        NodeKind::GLOSSY,
        {
            {    "color", tint},
            {"roughness", 0.8f}
    });
    graph.SetProperty(single, "distribution", std::string{"GGX"});
    mesh->SetMaterial(graph.Compile(single));
    Check(glossy > measure("Glossy single"), "Missing glossy energy compensation");
    mesh->SetMaterial(graph.Principled(tint, 0.8f, 0.65f));
    measure("Principled multi");

    /*
     * The level changes the effective dielectric IOR independently of
     * the metallic tint. Exercise both energy settings on the same node.
     */
    const auto layered = graph.Add(
        NodeKind::PRINCIPLED,
        {
            {   "baseColor",                 tint},
            {   "roughness",                0.58f},
            {   "metalness",                0.25f},
            {    "specular",                 0.3f},
            {"specularTint", Color{1, 0.6f, 0.2f}}
    });
    mesh->SetMaterial(graph.Compile(layered));
    measure("Principled tint");
    graph.SetProperty(layered, "distribution", std::string{"GGX"});
    mesh->SetMaterial(graph.Compile(layered));
    measure("Principled single");

    /*
     * Check the F82 color with the dielectric layer disabled at a grazing angle.
     */
    graph.Set(layered, "specular", 0.f);
    graph.Set(layered, "roughness", 1.f);
    graph.SetProperty(layered, "distribution", std::string{"MULTI_GGX"});
    mesh->SetMaterial(graph.Compile(layered));
    sun->position_.Set(-1.7320508f, 0, 1);
    mesh->rotation_.Set(0, -1.04719755f, 0);
    measure("Principled edge");
    mesh->rotation_.Set(0, 0, 0);
    sun->position_.Set(0.5f, 0.35f, 1);

    /*
     * Test both sides of the same interface so that the two energy grids cannot be swapped.
     */
    mesh->SetMaterial(graph.Glass(tint, 0.8f, 1.5f));
    measure("Glass multi");
    mesh->rotation_.Set(0, std::numbers::pi_v<float>, 0);
    Check(measure("Glass exit") > 0.001f, "Missing internal reflection");

    /*
     * Illuminate through the boundary. A reflection-only match cannot verify the
     * transmission Jacobian or detect an extra radiance factor of eta squared.
     */
    sun->position_.Set(0.5f, 0.35f, -1);
    mesh->rotation_.Set(0, 0, 0);
    Check(measure("Glass transmission") > 0.001f, "Missing refracted light");
    const auto glass = graph.Add(
        NodeKind::GLASS,
        {
            {    "color", tint},
            {"roughness", 0.8f},
            {      "ior", 1.5f}
    });
    graph.SetProperty(glass, "distribution", std::string{"GGX"});
    mesh->SetMaterial(graph.Compile(glass));
    measure("Glass single");

    /*
     * Keep a single graph alive as the two transmission distributions and
     * the interface orientation change. A front light cannot reach this lobe.
     */
    /*
     * Use a geometric normal for the analytic test. A smooth normal round trip in
     * Cycles moves the half vector enough to measure the normal codec instead.
     * The material grid also checks the original smooth shading separately.
     */
    mesh->SetGeometry(std::make_shared<Geometry>(std::vector<Vertex>{
        {{-8, -8, 0},    {0, 1}, {}},
        { {8, -8, 0},    {1, 1}, {}},
        {  {0, 8, 0}, {0.5f, 0}, {}}
    }));
    const auto boundary = graph.RefractionNode(tint, 0.72f, 1.45f);
    const auto original = graph.Compile(boundary);
    Check(
        original.Standard()->microfacet_ == MicrofacetModel::REFRACTION_BECKMANN,
        "Unexpected refraction distribution");
    Reject([&] { graph.SetProperty(boundary, "distribution", "MULTI_GGX"); });
    mesh->SetMaterial(original);
    sun->position_.Set(0.22f, 0.05f, -1);
    const float gaussian = measure("Refraction Beckmann");
    Check(gaussian > 0.01f, "Missing Gaussian transmission");
    graph.SetProperty(boundary, "distribution", "GGX");
    mesh->SetMaterial(graph.Compile());
    const float ggx = measure("Refraction GGX");
    Check(
        ggx > 0.01f && std::abs(gaussian - ggx) > 1.e-3f, "Refraction distribution edit was lost");

    /*
     * A light sample beyond the Snell cone must use the absolute Jacobian.
     * This detects mistakenly reusing the path direction rejection test.
     */
    sun->position_.Set(0.8f, 0.f, -0.6f);
    Check(measure("Refraction grazing") > 0.f, "Missing grazing transmission");
    sun->position_.Set(0.22f, 0.05f, -1);
    mesh->rotation_.Set(0, std::numbers::pi_v<float>, 0);
    Check(measure("Refraction inside") > 0.f, "Missing internal refraction");
    mesh->rotation_.Set(0, 0, 0);
    graph.Set(boundary, "ior", 1.f / 1.45f);
    mesh->SetMaterial(graph.Compile());
    Check(measure("Refraction reciprocal") > 0.f, "The exterior IOR was clamped to air");
    graph.Connect(graph.Multiply(graph.LightPath(), 1.45f), boundary, "ior");
    graph.Connect(graph.Multiply(graph.LightPath(), 0.72f), boundary, "roughness");
    graph.Connect(
        graph.Rgb(graph.Multiply(graph.LightPath(), 0.8f), 0.65f, 0.12f), boundary, "color");
    mesh->SetMaterial(graph.Compile());
    Check(
        std::abs(measure("Refraction live inputs") - ggx) < 1.e-4f,
        "Dynamic refraction inputs changed");

    /*
     * A shared UV input occupies both scalar channels. The index exceeds
     * one and both values are exactly representable in binary16. Compare
     * against independently authored constants to catch clipping in a map.
     */
    const auto pattern = graph.Checker({1.5f, 0.75f, 0}, {1.5f, 0.75f, 0}, 2.f);
    graph.Connect(graph.Uv(), pattern, "vector");
    const auto  channels = graph.SplitRgb(pattern);
    const auto  mapped   = graph.Refraction(tint, channels[1], channels[0]);
    const auto& map      = mapped.Standard()->metallic_roughness_map_;
    Check(map && map->IsRgba16f(), "An optical map lost its linear range");
    mesh->SetMaterial(mapped);
    const float observed = measure("Refraction parameter map");
    mesh->SetMaterial(graph.Refraction(tint, 0.75f, 1.5f));
    Check(
        observed > 0.01f && std::abs(measure("Refraction map control") - observed) < 1.e-4f,
        "Packed refraction parameters differ from the constant closure");
    mesh->SetMaterial(original);
    Check(measure("Refraction restored") == gaussian, "Refraction snapshot changed");
    sun->position_.Set(0.5f, 0.35f, 1);
    Check(measure("Refraction front") == 0.f, "A refractive lobe reflected front-side light");
    mesh->SetGeometry(plane);
    sun->position_.Set(0.5f, 0.35f, -1);

    /*
     * Sample both signs of the tangent correlation. A normal-incidence probe
     * cannot distinguish the two branches of the rough diffuse response.
     */
    if (backend == TraceBackend::CPU || backend == TraceBackend::WEBGPU_COMPUTE ||
        backend == TraceBackend::METAL_COMPUTE || backend == TraceBackend::METAL_RAY_TRACING ||
        backend == TraceBackend::VULKAN_COMPUTE || backend == TraceBackend::VULKAN_RAY_TRACING) {
        const auto diffuse = graph.Add(
            NodeKind::DIFFUSE,
            {
                {    "color",  tint},
                {"roughness", 0.85f}
        });
        mesh->SetMaterial(graph.Compile(diffuse));
        camera.position_.Set(2.4f, 0, 3);
        camera.LookAt(0, 0, 0);
        sun->position_.Set(1.8f, 0, 1);
        const auto aligned = measure("Rough diffuse aligned");
        sun->position_.Set(-1.8f, 0, 1);
        Check(aligned > measure("Rough diffuse opposed"), "Missing diffuse backscatter");
    }
}

/**
 * @brief Compare colored glass reflection with the analytical tint at a planar boundary.
 * @param backend Required adapter. A fallback is a test failure.
 * @throws std::runtime_error For an uncolored glass lobe or unsupported material.
 */
void CheckGlass(TraceBackend backend) {
    ShaderGraph graph;
    const auto  node = graph.Add(
        NodeKind::GLASS,
        {
            {"roughness",                    0.4f},
            {      "ior",                    1.5f},
            {    "color", Color{0.8f, 0.4f, 0.2f}}
    });

    /*
     * Single scattering preserves the exact linear interface tint.
     */
    graph.SetProperty(node, "distribution", std::string{"GGX"});
    Scene scene;
    scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(3, 3), graph.Compile(node));
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    sun->position_.Set(0.5f, 0.35f, 1);
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 3);
    Renderer renderer;
    renderer.options_.backend_ = backend;
    renderer.SetSize(8, 8);
    renderer.SetSampling(4, 1);
    const auto frame = renderer.Render(scene, camera);
    Check(
        frame && frame.backend_ == backend && frame.linear_pixels_.size() == 64 &&
            frame.gpu_integration_ == (backend != TraceBackend::CPU),
        "Missing glass frame");
    for (const auto& pixel : frame.linear_pixels_) {
        Check(
            pixel.r_ > 1e-4f && std::abs(pixel.r_ - 2 * pixel.g_) < 1e-5f &&
                std::abs(pixel.r_ - 4 * pixel.b_) < 1e-5f,
            "Dielectric reflection lost its interface tint");
    }
}

/**
 * @brief Render primary and indirect rays with separate background and environment controls.
 * @param backend Explicit adapter required for this render.
 */
void CheckRender(TraceBackend backend) {
    CheckGlass(backend);
    auto renderer              = Host();
    renderer.options_.backend_ = backend;
    Scene scene;
    scene.background_ = Color{0.02f, 0.03f, 0.7f, 1};
    auto camera       = MakePerspectiveCamera(50, 1.25f);
    camera.position_.Set(glm::vec3{0, 0, 3});
    camera.LookAt(glm::vec3{0});
    const auto mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(1.8f, 1.8f), CheckGraph());
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    sun->position_.Set(glm::vec3{2, 0, 4});
    const auto result = renderer.Render(scene, camera);
    Check(bool(result), result.error_);
    Check(
        result.backend_ == backend && result.gpu_integration_ == (backend != TraceBackend::CPU),
        "Backend changed during integration");
    Check(
        result.linear_pixels_.size() == 1280 && result.sampling_.paths_ == 5120,
        "Unexpected image or path count");
    constexpr unsigned kCenter = 16 * 40 + 20;
    const auto         center  = result.linear_pixels_[kCenter];
    Check(
        center.r_ > 0.2f && center.r_ > 3 * center.g_ && result.linear_pixels_[0].b_ > 0.69f,
        "Graph color, camera or background mismatch");

    /*
     * Reversing the source must darken the front. A separate IBL then restores illumination
     * while camera misses retain the authored blue background.
     */
    sun->position_.Set(0, 0, -4);
    const auto dark = renderer.Render(scene, camera);
    Check(dark && dark.linear_pixels_[kCenter].r_ < 0.01f, "Reversed sun lit the front face");
    const std::array<float, 6> white{1, 1, 1, 1, 1, 1};
    scene.environment_ = Environment::FromEquirectangular({2, 1}, white);
    const auto lit     = renderer.Render(scene, camera);
    Check(
        lit && lit.linear_pixels_[kCenter].r_ > 0.1f && lit.linear_pixels_[0].b_ > 0.69f,
        "IBL and primary background were coupled");
    scene.background_environment_ = scene.environment_;
    scene.background_intensity_   = 0.25f;
    const auto sky                = renderer.Render(scene, camera);
    Check(sky && std::abs(sky.linear_pixels_[0].r_ - 0.25f) < 0.01f, "Sky gain mismatch");
    if (backend == TraceBackend::CPU) {
        renderer.options_.cpu_threads_ = 1;
        Check(
            renderer.Render(scene, camera).image_.pixels_ == sky.image_.pixels_,
            "Changing worker count changed deterministic sampling");
    }

    /*
     * A valid zero-bounce request keeps primary visibility. An advertised OIDN
     * device must actually finish filtering, even for very small test images.
     */
    renderer.SetSampling(1, 0);
    const auto direct = renderer.Render(scene, camera);
    Check(
        direct && direct.sampling_.paths_ == 1280 &&
            std::abs(direct.linear_pixels_[0].r_ - 0.25f) < 0.01f,
        "Zero bounce request lost primary visibility");
    renderer.options_.denoise_ = true;
    const auto filtered        = renderer.Render(scene, camera);
    Check(
        filtered && (filtered.denoised_ || !filtered.denoise_error_.empty()),
        "Missing OIDN success or failure");
    if (Tracer::SupportsDenoise(*result.device_)) {
        Check(filtered.denoised_, filtered.denoise_error_);
    }
    renderer.SetSampling(0, 0);
    Check(
        renderer.Render(scene, camera).error_code_ == TraceError::INVALID_INPUT,
        "Zero samples accepted");
    std::cout << "Verified backend " << int(backend) << " on " << result.device_->name_
              << (filtered.denoised_ ? " with OIDN" : " without OIDN") << '\n';
}

/**
 * @brief Recover film and aperture sampling through an emissive world-position graph.
 * @param backend Explicit path device without fallback.
 * @param executable Optional independent Cycles host for the CPU reference.
 * @throws std::runtime_error For invalid camera samples or a changed sequence on replay.
 */
void CheckFilm(TraceBackend backend, const std::filesystem::path& executable) {
    /*
     * An oversized plane exposes the first two moments of the ray footprint
     * without silhouettes, occlusion or direct-light sampling noise.
     */
    ShaderGraph graph;
    const auto  position = graph.SplitXyz(graph.Geometry().position_);
    const auto  x        = graph.Math("MULTIPLY_ADD", position[0], 0.25f, 0.5f);
    const auto  y        = graph.Math("MULTIPLY_ADD", position[1], 0.25f, 0.5f);
    Scene       scene;
    scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(8, 8),
        graph.Emission(graph.Rgb(x, y, graph.Multiply(x, y))));
    OrthographicCamera ortho{-1.5f, 1.5f, 0.75f, -0.75f};
    ortho.position_.Set(0, 0, 2);
    PhysicalCamera lens{50, 36, 18};
    lens.position_.Set(0, 0, 2);
    lens.SetFocusDistance(0.31f);
    lens.SetAperture(0.8f);

    auto renderer = Host();
    renderer.SetSize(16, 8);
    renderer.options_.backend_ = backend;
    auto host                  = Host();
    host.SetSize(16, 8);
    const auto measure = [&](const Camera& camera, unsigned count, unsigned seed) {
        const bool procedural =
            renderer.options_.camera_sampling_ == CameraSampling::PROCEDURAL_SOBOL;
        const auto label = std::string{procedural ? "Procedural " : ""} +
                           (&camera == &ortho ? "Film " : "Pupil ") + std::to_string(count) +
                           " SPP seed " + std::to_string(seed) + " device " +
                           std::to_string(int(backend));
        renderer.SetSampling(count, 0);
        renderer.options_.seed_ = seed;
        const auto frame        = renderer.Render(scene, camera);
        Check(
            frame && frame.backend_ == backend &&
                frame.gpu_integration_ == (backend != TraceBackend::CPU),
            "Unexpected camera sampling device");
        if (backend != TraceBackend::CPU) {
            host.SetSampling(count, 0);
            host.options_.seed_            = seed;
            host.options_.camera_sampling_ = renderer.options_.camera_sampling_;
            CheckReferenceFrame(frame, host.Render(scene, camera), label, "CPU");
        } else if (!procedural && !executable.empty()) {
            CheckReferenceFrame(
                frame, Detail::RenderCycles(scene, camera, renderer.options_, executable), label);
        }
        /*
         * Nondivisible tiles expose accidental tile-local seeds. Tiny batches
         * force the scheduler to resume in the middle of a sequence.
         */
        if (count == 7) {
            renderer.options_.gpu_batch_size_ = 37;
            renderer.options_.tile_size_      = {5, 3};
            const auto replay                 = renderer.Render(scene, camera);
            Check(bool(replay), replay.error_);
            CheckReferenceFrame(replay, frame, label, "retiled");
            renderer.options_.tile_size_      = {};
            renderer.options_.gpu_batch_size_ = TraceOptions{}.gpu_batch_size_;
        }
        return frame;
    };
    measure(ortho, 1, 1);
    measure(ortho, 2, 1);
    measure(ortho, 7, 0);
    measure(ortho, 7, 1234567);
    measure(ortho, 257, 42);
    measure(lens, 1, 1);
    measure(lens, 7, 1234567);
    measure(lens, 64, 42);

    /*
     * Both single-sample modes have the same header length. A cache keyed
     * only by buffer size would silently reuse the wrong pixel distribution.
     */
    const auto center                  = measure(ortho, 1, 1);
    renderer.options_.camera_sampling_ = CameraSampling::PROCEDURAL_SOBOL;
    const auto jittered                = measure(ortho, 1, 1);
    Check(
        std::abs(center.linear_pixels_[0].r_ - jittered.linear_pixels_[0].r_) > 1.e-4f,
        "Switching camera sequences did not change the first sample");
    measure(ortho, 7, 1234567);
    measure(lens, 7, 1234567);
    const auto converged = measure(ortho, 1024, 42);
    for (unsigned i = 0; i < 128; ++i) {
        const auto  pixel = converged.linear_pixels_[i];
        const float red   = 0.125f + (float(i % 16) + 0.5f) * 0.046875f;
        const float green = 0.6875f - (float(i / 16) + 0.5f) * 0.046875f;
        Check(
            std::abs(pixel.r_ - red) < 1.e-4f && std::abs(pixel.g_ - green) < 1.e-4f &&
                std::abs(pixel.b_ - red * green) < 1.e-4f,
            "Procedural film integral changed");
    }
    renderer.options_.camera_sampling_ = CameraSampling::TABULATED_SOBOL;
    const auto restored                = measure(ortho, 1, 1);
    CheckReferenceFrame(restored, center, "Film", "restored");
    measure(ortho, 2, 1);
}

/**
 * @brief Check projection, display gain and defocus against an emissive edge.
 * @param backend Explicit integration backend.
 * @throws std::runtime_error If lens parameters do not affect the expected pixels.
 */
void CheckLens(TraceBackend backend) {
    PhysicalCamera camera{50, 36, 24};
    camera.SetSensorSize(32, 24);
    Check(
        std::abs(camera.FocalLength() - 50) < 0.001f && camera.FilmWidth() == 32 &&
            camera.FilmHeight() == 24,
        "Sensor change lost the focal length");
    Reject([&] { camera.SetSensorSize(0, 24); });
    Reject([&] { camera.SetFocusDistance(-1); });
    Reject([&] { camera.SetAperture(0); });
    Reject([&] { camera.SetExposure(0, 100); });
    camera.SetAperture(1);
    camera.SetFocusDistance(1);
    camera.SetExposure(1.f / 128, 100, 7);
    Check(std::abs(camera.Ev100() - 7) < 0.00001f, "Invalid EV100");

    /*
     * A vertical edge exactly on a pixel boundary must stay sharp for every lens
     * sample when the light-emitting plane is at the selected focus distance.
     */
    ShaderGraph graph;
    const auto  source = graph.Add(NodeKind::EMISSION);
    graph.Set(source, "color", Color{0.2f, 0.2f, 0.2f});
    graph.SetSurface(source);
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    auto mesh = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(1, 1), graph.Compile());
    mesh->position_.Set(0.5f, 0, -1);
    Renderer renderer;
    renderer.SetSize(64, 48);
    renderer.SetSampling(32, 0);
    renderer.options_.backend_ = backend;
    const auto sharp           = renderer.Render(scene, camera);
    Check(bool(sharp), sharp.error_);
    constexpr std::size_t kEdge = 24 * 64 + 31;
    Check(
        sharp.linear_pixels_[kEdge].r_ < 0.001f && sharp.linear_pixels_[kEdge + 1].r_ > 0.199f,
        "Focus plane is blurry");
    camera.SetFocusDistance(0.25f);
    const auto blurred = renderer.Render(scene, camera);
    Check(bool(blurred), blurred.error_);
    float spill = 0;
    for (unsigned y = 0; y < 48; ++y) {
        spill += blurred.linear_pixels_[y * 64 + 29].r_;
    }
    std::cout << "Lens spill " << spill << "\n";
    Check(spill > 1 && spill < 5, "No defocus beyond the focal plane");
    camera.SetFocusDistance(1);
    camera.SetExposure(1.f / 128, 200, 7);
    const auto brighter = renderer.Render(scene, camera);
    Check(
        brighter &&
            brighter.image_.pixels_[4 * (kEdge + 1)] > sharp.image_.pixels_[4 * (kEdge + 1)] &&
            brighter.linear_pixels_[kEdge + 1].r_ == sharp.linear_pixels_[kEdge + 1].r_,
        "Display gain changed linear radiance or ignored ISO");
}

/**
 * @brief Validate LM-63 parsing, projection, graph rebinding and immutable texture reuse.
 * @throws std::runtime_error On a stale binding, incorrect intensity or wrong texture format.
 * @throws std::system_error If creating the file fixture fails.
 */
void CheckPhotometry() {
    const auto directory = Common::TemporaryDirectory::Create();
    if (!directory) {
        throw std::system_error(directory.GetError());
    }
    const auto        path   = directory.GetValue().Path() / "beam.ies";
    const std::string header = "IESNA:LM-63-2002\r\nTILT=NONE\r\n";
    const std::string body =
        "1,-1,2,4,1,1,2,0,0,0\r\n0.5 0.75 10\r\n0 30 60 90\r\n0\r\n80 48 10 0\r\n";
    {
        std::ofstream file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(path, std::ios::binary);
        file << header << body;
        file.close();
    }
    const auto      profile = IesProfile::Load(path);
    constexpr float kPeak   = 80.f * 0.75f * (4.f * std::numbers::pi_v<float> / 177.83f);
    Check(profile->Source() == header + body, "IES text changed at import");
    Check(std::abs(profile->Sample({0, 0, -2}) - kPeak) < 1.e-5f, "Incorrect candela scale");
    Check(
        profile->Sample({0, 0, 0}) == 0 && profile->Sample({0, 0, 1}) == 0 &&
            profile->Sample({1, 0, 0}) == 0,
        "Outside IES coverage");
    Check(
        std::abs(profile->Sample({1, 0, -1}) - profile->Sample({0, 5, -5})) < 1.e-5f,
        "Axially symmetric profile depends on azimuth");

    /*
     * Dimensions come from untrusted file contents. Reject oversized counts
     * before allocating any table and reject ambiguous knots before sampling.
     */
    for (const char* invalid :
         {"1 -1 1 999999999 2 1",
          "1 -1 1 4 -2 1",
          "1 -1 1 4 2 4",
          "1 -1 1 2 1 1 2 0 0 0 1 1 10 0 0 0 1 2",
          "1 -1 1 2 1 1 2 0 0 0 1 1 10 0 90 0 1",
          "1 -1 1 2 1 1 2 0 0 0 1 1 10 0 90 0 nan 2"}) {
        Reject([&] { (void)IesProfile::Parse(header + invalid); });
    }
    Reject([&] { (void)IesProfile::Parse(body); });
    ShaderGraph graph;
    Reject([&] { (void)graph.UvDirection(180.f); });
    Reject([&] { (void)graph.UvDirection(std::numeric_limits<float>::quiet_NaN()); });
    const auto ray  = graph.UvDirection();
    const auto beam = graph.IesTexture(profile, ray);
    Reject([&] { graph.SetIesProfile(ray.first, profile); });
    const auto image  = graph.Bake(beam.first, beam.second, {9, 9});
    const auto center = Detail::SampleMaterialTexture(*image, {0.5f, 0.5f});
    Check(
        image->IsRgba16f() && std::abs(center.r - kPeak) < 0.003f,
        "Photometric texture clipped HDR radiance");
    graph.SetBakeSize({32, 32});
    const auto material = graph.Emission(beam);
    const auto map      = material.Standard()->emissive_map_;
    Check(map && map->IsRgba16f(), "Missing HDR emission texture");
    const auto colored = graph.Emission({0.4f, 0.25f, 0.6f}, beam);
    const auto gainMap = colored.Standard()->emissive_map_;
    Check(
        gainMap && gainMap->IsRgba16f() && colored.Standard()->emissive_.g_ == 0.25f &&
            colored.Standard()->emissive_intensity_ == 1.f,
        "Spatial emission strength lost its tint");
    const auto blue = graph.Emission({0.15f, 0.25f, 1.f}, beam);
    Check(blue.Standard()->emissive_map_ == gainMap, "Recoloring a lamp rebuilt the gain map");
    graph.SetBakeSize({17, 17});
    const auto tint  = graph.Checker({0.125f, 0.25f, 0.5f}, {0.5f, 0.25f, 0.125f}, 3.f);
    const auto mixed = graph.Emission(tint, beam);
    const auto product =
        Detail::SampleMaterialTexture(*mixed.Standard()->emissive_map_, {0.5f, 0.5f});
    Check(
        std::abs(product.g - kPeak * 0.25f) < 0.002f && product.a == 1.f,
        "Spatial intensity and tint were not combined in linear RGB");
    graph.SetBakeSize({32, 32});
    const auto restored    = graph.Emission(beam);
    const auto restoredMap = restored.Standard()->emissive_map_;
    graph.SetIesProfile(beam.first, profile);
    Check(
        graph.Compile().Standard()->emissive_map_ == restoredMap,
        "Unchanged IES profile invalidated the bake");
    graph.SetIesProfile(beam.first, IesProfile::Parse(header + body));
    Check(
        graph.Compile().Standard()->emissive_map_ != restoredMap &&
            material.Standard()->emissive_map_ == map,
        "Photometric texture did not follow profile ownership");
    graph.SetIesProfile(beam.first, {});
    const auto missing = graph.Compile();
    Check(
        !missing.Standard()->emissive_map_ ||
            Detail::SampleMaterialTexture(*missing.Standard()->emissive_map_, {0.5f, 0.5f}).x ==
                100.f,
        "Missing photometry retained old data");

    const auto implicit = graph.IesTexture(profile);
    Reject([&] { (void)graph.Bake(implicit.first, implicit.second, {4, 4}); });
    const auto sky = graph.Add(
        NodeKind::BACKGROUND,
        {
            {"color", implicit}
    });
    const auto environment = graph.CompileEnvironment(sky, {64, 32});
    Check(!environment->UniformRadiance(), "Incoming world direction collapsed to a constant");
}

/**
 * @brief Decode a one-row Radiance file before connecting it to a world.
 * @throws std::runtime_error If HDR range, row order or opacity changed.
 * @throws std::system_error If the temporary fixture cannot be created.
 */
void CheckHdrSource() {
    const auto directory = Common::TemporaryDirectory::Create();
    if (!directory) {
        throw std::system_error(directory.GetError());
    }
    const auto path = directory.GetValue().Path() / "studio.hdr";
    {
        /*
         * RGBE has a shared exponent per pixel. These two uncompressed
         * pixels contain (2, 1, 0.5) and (0.25, 0.5, 1) in scene units.
         */
        constexpr std::array<std::uint8_t, 8> kPixels{128, 64, 32, 130, 32, 64, 128, 129};
        std::ofstream                         file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(path, std::ios::binary);
        file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 2\n";
        file.write(reinterpret_cast<const char*>(kPixels.data()), kPixels.size());
        file.close();
    }
    const auto source = Texture::LoadHdr(path);
    Check(source->IsRgba16f() && source->GetImage().size_ == PixelSize{2, 1}, "Invalid HDR layout");
    Check(
        Detail::SampleMaterialTexture(*source, {0.25f, 0.5f}) == glm::vec4{2, 1, 0.5f, 1} &&
            Detail::SampleMaterialTexture(*source, {0.75f, 0.5f}) == glm::vec4{0.25f, 0.5f, 1, 1},
        "HDR file decoder changed linear radiance or opacity");
}

/**
 * @brief Exercise live sky edits, closure fan-out, group aliases and independent IBL reuse.
 * @throws std::runtime_error For a stale publication, discarded radiance or crossed ray branches.
 */
void CheckWorldOutputs() {
    ShaderGraph graph;

    /*
     * A disconnected terminal has no light. A mix with one input
     * unconnected still scales the other input by its declared weight.
     */
    const auto output = graph.Add(NodeKind::OUTPUT_WORLD);
    const auto empty  = graph.CompileWorld(output);
    Check(
        empty.background_ == empty.lighting_ && empty.lighting_->UniformRadiance() == glm::vec3{0},
        "Disconnected World Output emitted light");
    const auto blue  = graph.BackgroundNode({0, 0, 1}, 2.f);
    const auto red   = graph.BackgroundNode({1, 0, 0});
    const auto blend = graph.MixShader(blue, red, 0.25f);
    graph.Connect(blend, "surface", output, "surface");
    const auto initial = graph.CompileWorld();
    Check(
        initial.background_ == initial.lighting_ &&
            initial.lighting_->UniformRadiance() == glm::vec3{0.25f, 0, 1.5f},
        "Background interpolation clipped HDR");
    graph.Disconnect(blend, "second");
    Check(
        graph.CompileEnvironment()->UniformRadiance() == glm::vec3{0, 0, 1.5f},
        "Missing input changed the surviving weight");
    graph.Connect(red, "background", blend, "second");
    graph.Set(blend, "factor", 3.f);
    Check(
        graph.CompileWorld().lighting_->UniformRadiance() == glm::vec3{1, 0, 0},
        "World mix exceeded its upper limit");
    graph.Set(blend, "factor", -2.f);
    Check(
        graph.CompileWorld().lighting_->UniformRadiance() == glm::vec3{0, 0, 2},
        "World mix exceeded its lower limit");

    /*
     * Pass a background through a shader group, including an indirect
     * edit in the child. Aliasing the shader twice must double its energy.
     */
    auto       layer = std::make_shared<ShaderGraph>();
    const auto port  = layer->SurfaceInput("sky");
    const auto glow  = layer->EmissionNode({0, 0.25f, 0});
    layer->SetSurface(layer->AddShader(port, glow));
    const auto group = graph.Group(
        layer,
        {
            {"sky", ShaderLink{red, "background"}}
    });
    const auto sum      = graph.AddShader(group, group);
    const auto split    = graph.MixShader(blue, sum, graph.LightPath());
    const auto terminal = graph.WorldOutput(split);
    const auto held     = graph.CompileWorld(terminal);
    Check(
        held.background_->UniformRadiance() == glm::vec3{2, 0.5f, 0} &&
            held.lighting_->UniformRadiance() == glm::vec3{0, 0, 2},
        "World group lost a closure");
    layer->Set(glow, "strength", 3.f);
    const auto updated = graph.CompileWorld();
    Check(
        updated.background_->UniformRadiance() == glm::vec3{2, 1.5f, 0} &&
            held.background_->UniformRadiance() == glm::vec3{2, 0.5f, 0},
        "World group edit leaked");
    graph.Set(blue, "strength", -1.f);
    Reject([&] { (void)graph.CompileWorld(); });
    graph.Set(blue, "strength", 1.f);
    const auto repaired = graph.CompileWorld();
    Check(
        repaired.lighting_->UniformRadiance() == glm::vec3{0, 0, 1} &&
            updated.lighting_->UniformRadiance() == glm::vec3{0, 0, 2},
        "Failed edit replaced IBL");
    const auto unsupported = graph.Output(graph.LightPath(), "glossyDepth");
    graph.Connect(unsupported, split, "factor");
    Reject([&] { (void)graph.CompileWorld(); });
    Reject([&] { (void)graph.CompileWorld(graph.WorldOutput(graph.DiffuseNode({1, 1, 1}))); });
    Reject([&] { (void)graph.WorldOutput(terminal); });
    graph.Remove(terminal);
    Reject([&] { (void)graph.CompileWorld(); });
}

/**
 * @brief Verify world graph ownership, cached publication and all six signed sky axes.
 * @throws std::runtime_error For an invalid publication, stale dependency or incorrect sky.
 */
void CheckWorld() {
    ShaderGraph graph;
    Reject([&] { (void)graph.CompileEnvironment(); });
    const auto root = graph.Add(NodeKind::BACKGROUND);
    Reject([&] { graph.SetSurface(root); });
    Reject([&] { (void)graph.CompileEnvironment(root, {0, 1}); });
    graph.Set(root, "color", Color{1.5f, 0.5f, 0.25f});
    graph.Set(root, "strength", 2.f);
    const auto uniform = graph.CompileEnvironment(root);
    Check(uniform->UniformRadiance() == glm::vec3{3, 1, 0.5f}, "World clipped linear HDR");
    Check(graph.CompileEnvironment() == uniform, "Unchanged sky rebaked");
    const auto surface = graph.Add(NodeKind::PRINCIPLED);
    graph.SetSurface(surface);
    graph.Set(surface, "roughness", 0.65f);
    Check(graph.CompileEnvironment() == uniform, "Surface edit rebuilt the sky");
    graph.Set(root, "strength", -1.f);
    Reject([&] { (void)graph.CompileEnvironment(); });
    graph.Set(root, "strength", 1.f);
    const auto dimmer = graph.CompileEnvironment();
    Check(
        dimmer->UniformRadiance() == glm::vec3{1.5f, 0.5f, 0.25f} &&
            uniform->UniformRadiance() == glm::vec3{3, 1, 0.5f},
        "World publication changed a retained scene");

    /*
     * Encode the world direction in linear radiance. The cardinal probes
     * exercise both poles and the longitude seam without using the projection
     * function to compute expected samples.
     */
    constexpr PixelSize        kSize{64, 32};
    constexpr auto             kPi = std::numbers::pi_v<float>;
    std::vector<std::uint16_t> pixels;
    pixels.reserve(kSize.width_ * kSize.height_ * 4);
    for (int y = 0; y < kSize.height_; ++y) {
        const float latitude = kPi * (0.5f - (y + 0.5f) / kSize.height_);
        for (int x = 0; x < kSize.width_; ++x) {
            const float     angle = 2.f * kPi * ((x + 0.5f) / kSize.width_ - 0.5f);
            const glm::vec3 ray{
                std::cos(latitude) * std::cos(angle),
                std::sin(latitude),
                std::cos(latitude) * std::sin(angle)};
            for (const float sample : {1.f + ray.x, 1.f + ray.y, 1.f + ray.z, 1.f}) {
                pixels.push_back(glm::packHalf1x16(sample));
            }
        }
    }
    const auto source = graph.EnvironmentTexture(Texture::FromRgba16f(kSize, std::move(pixels)));
    graph.Connect(source.first, source.second, root, "color");
    const auto sky = graph.CompileEnvironment(root, kSize);
    Check(
        !sky->UniformRadiance() && graph.CompileEnvironment(root, kSize) == sky,
        "Directional sky cached as a constant or needlessly recomputed");
    const auto gain = graph.Add(NodeKind::NUMBER);
    graph.SetOutput(gain, "value", 1.f);
    graph.Connect(gain, "value", root, "strength");
    const auto linked = graph.CompileEnvironment(root, kSize);
    Check(linked != sky, "Linked radiance reused the previous program");
    for (int axis = 0; axis < 3; ++axis) {
        for (float sign : {-1.f, 1.f}) {
            glm::vec3 ray{0};
            ray[axis]         = sign;
            const auto sample = Detail::SampleEnvironmentAtlas(*sky->Atlas(), ray, {0, 0, 0, 1});
            const auto composed =
                Detail::SampleEnvironmentAtlas(*linked->Atlas(), ray, {0, 0, 0, 1});
            Check(
                glm::length(sample - composed) < 0.005f,
                "World projection changed after linking gain");
            Check(glm::length(sample - (1.f + ray)) < 0.025f, "Incorrect HDR panorama orientation");
        }
    }

    /*
     * Only the lighting branch sees the panorama. Repeated edits of
     * the other branch must not convolve or upload its texture again.
     */
    const auto tint     = graph.BackgroundNode({0.25f, 0.5f, 0.75f});
    const auto camera   = graph.LightPath();
    const auto pair     = graph.WorldOutput(graph.MixShader(root, tint, camera));
    const auto original = graph.CompileWorld(pair, kSize);
    graph.Set(tint, "strength", 2.f);
    const auto changed = graph.CompileWorld(pair, kSize);
    Check(
        changed.lighting_ == original.lighting_ && !changed.lighting_->UniformRadiance() &&
            original.background_->UniformRadiance() == glm::vec3{0.25f, 0.5f, 0.75f} &&
            changed.background_->UniformRadiance() == glm::vec3{0.5f, 1.f, 1.5f},
        "Editing the camera sky invalidated the HDR lighting");
    graph.SetOutput(gain, "value", 0.5f);
    const auto relit = graph.CompileWorld(pair, kSize);
    Check(
        relit.background_ == changed.background_ && relit.lighting_ != changed.lighting_,
        "Lighting edit changed an independent camera field");
    const auto directional = graph.WorldOutput(graph.AddShader(root, root));
    const auto doubled     = graph.CompileWorld(directional, kSize);
    const auto weighted =
        graph.WorldOutput(graph.MixShader(tint, root, graph.Multiply(source, 0.25f)));
    const auto masked = graph.CompileWorld(weighted, kSize);
    for (const auto ray : {
             glm::vec3{1, 0, 0},
             glm::vec3{0, 1, 0},
             glm::vec3{0, 0, 1}
    }) {
        const auto rgb  = 1.f + ray;
        const auto read = [&](const WorldLighting& result) {
            return Detail::SampleEnvironmentAtlas(*result.lighting_->Atlas(), ray, {0, 0, 0, 1});
        };
        const auto weight = glm::dot(rgb, glm::vec3{0.2126f, 0.7152f, 0.0722f}) * 0.25f;
        Check(
            glm::length(read(doubled) - rgb) < 0.026f &&
                glm::length(
                    read(masked) -
                    ((1.f - weight) * glm::vec3{0.5f, 1, 1.5f} + weight * 0.5f * rgb)) < 0.026f,
            "Directional closure masking lost a sample");
    }
    graph.SetOutput(gain, "value", 1.f);
    graph.SetImage(source.first, {});
    const auto missing = graph.CompileEnvironment(root, kSize);
    Check(missing->UniformRadiance() == glm::vec3{1, 0, 1}, "Cleared panorama retained old pixels");
    graph.Remove(root);
    Reject([&] { (void)graph.CompileEnvironment(); });
    Reject([&] { (void)graph.CompileEnvironment(root); });
}

/**
 * @brief Cross-check complex Fresnel response and inactive graph edits independently of a device.
 * @throws std::runtime_error For loss of angular accuracy, incorrect cache hits or stale maps.
 */
void CheckConductors() {
    /*
     * Use double-precision complex amplitudes as an oracle for the reduced
     * real-valued implementation, including the grazing and normal limits.
     */
    const Detail::Conductor copper{
        {0.27f, 0.68f, 1.32f},
        {3.61f, 2.62f, 2.29f}
    };
    for (unsigned step = 0; step <= 512; ++step) {
        const double cosine = step / 512.0;
        const auto   power  = copper.Reflectance(static_cast<float>(cosine));
        for (int channel = 0; channel < 3; ++channel) {
            const std::complex<double> index{copper.ior_[channel], copper.extinction_[channel]};
            const auto                 squared = index * index;
            const auto                 wave    = std::sqrt(squared - (1.0 - cosine * cosine));
            const auto                 s       = (cosine - wave) / (cosine + wave);
            const auto                 p = (squared * cosine - wave) / (squared * cosine + wave);
            Check(
                std::abs(power[channel] - 0.5 * (std::norm(s) + std::norm(p))) < 2.e-5,
                "Complex conductor Fresnel mismatch");
        }
    }

    ShaderGraph editor;
    const auto  mask       = editor.Checker({1, 0, 0}, {0, 0, 1}, 11.f);
    const auto  node       = editor.MetallicNode(mask, editor.Output(mask, "value"));
    const auto  first      = editor.Compile(node);
    const auto& parameters = first.Standard()->metallic_roughness_map_;
    Check(
        parameters && parameters->PixelBytes().size() == 16 &&
            parameters->Coordinates().scale_.x_ == 5.5f &&
            parameters->Sampling().magnification_ == TextureSampling::Filter::NEAREST,
        "A direct checker factor was resampled or lost its UV scale");
    const auto image = editor.Add(NodeKind::IMAGE);
    editor.Connect(image, "color", node, "ior");
    editor.SetImage(image, Texture::Checkerboard());
    editor.Disconnect(node, "ior");
    editor.Remove(image);
    Check(
        editor.Compile().shader_program_ == first.shader_program_,
        "Detached producers invalidated the published program");
    editor.SetProperty(node, "fresnelType", "PHYSICAL_CONDUCTOR");
    const auto physical = editor.Compile();
    editor.Set(mask, "scale", 5.f);
    const auto active = editor.Compile();
    Check(
        active.shader_program_ != physical.shader_program_ && active.Standard()->conductor_ &&
            active.Standard()->metallic_roughness_map_->Coordinates().scale_.x_ == 2.5f,
        "A checker shared with a hidden socket lost its live roughness consumer");
    editor.Disconnect(node, "roughness");
    const auto uniform = editor.Compile();
    editor.Set(mask, "scale", 7.f);
    Check(
        editor.Compile().shader_program_ == uniform.shader_program_,
        "A hidden checker discarded the current conductor program");
    editor.SetProperty(node, "fresnelType", "F82");
    const auto restored = editor.Compile();
    Check(
        restored.map_ && restored.map_->Coordinates().scale_.x_ == 3.5f &&
            !restored.Standard()->conductor_ && first.map_->Coordinates().scale_.x_ == 5.5f,
        "Reactivation lost dormant edits or modified an earlier snapshot");
}

/**
 * @brief Verify reuse and selective invalidation of independent UV branches during animation.
 * @throws std::runtime_error On redundant baking or a stale surface after a dependency edit.
 */
void CheckBakeReuse() {
    ShaderGraph graph;
    graph.SetBakeSize({32, 16});
    const auto uv    = graph.Add(NodeKind::UV_MAP);
    const auto scale = graph.Add(NodeKind::NUMBER);
    graph.SetOutput(scale, "value", 1.5f);
    const auto pattern = graph.Add(
        NodeKind::WAVE,
        {
            {"vector",       ShaderLink{uv, "uv"}},
            { "scale", ShaderLink{scale, "value"}}
    });
    const auto gradient = graph.Add(
        NodeKind::GRADIENT,
        {
            {"vector", ShaderLink{uv, "uv"}}
    });
    const auto root = graph.Add(
        NodeKind::PRINCIPLED,
        {
            {"baseColor",  ShaderLink{pattern, "value"}},
            {"roughness", ShaderLink{gradient, "value"}}
    });
    graph.SetSurface(root);
    const auto  original = graph.Compile();
    const auto& albedo   = original.map_;
    const auto& packed   = original.Standard()->metallic_roughness_map_;
    Check(albedo && packed, "Missing baked material maps");
    graph.SetOutput(scale, "value", 1.5f);
    Check(
        graph.Compile().shader_program_ == original.shader_program_,
        "No-op update rebuilt the graph");
    graph.Set(root, "metalness", 0.8f);
    const auto edited = graph.Compile();
    Check(
        edited.map_ == albedo && edited.Standard()->metallic_roughness_map_ == packed &&
            edited.Standard()->metalness_ == 0.8f,
        "Uniform edit rebaked an unrelated map");
    graph.SetOutput(scale, "value", 2.5f);
    const auto changed = graph.Compile();
    Check(
        changed.map_ != albedo && changed.Standard()->metallic_roughness_map_ == packed,
        "An upstream edit failed to invalidate precisely one dependency chain");
    graph.Remove(scale);
    const auto removed = graph.Compile();
    Check(
        removed.map_ != changed.map_ && removed.Standard()->metallic_roughness_map_ == packed,
        "Removing a source left stale bindings");
    graph.SetBakeSize({16, 32});
    const auto resized = graph.Compile();
    Check(
        resized.map_ != removed.map_ && resized.Standard()->metallic_roughness_map_ != packed,
        "Resolution change retained obsolete procedural maps");
}

/**
 * @brief Exercise concurrent trace compilation, failure recovery and bounded retention.
 * @throws std::runtime_error For redundant or stale variants or blocked unrelated requests.
 */
void CheckPipelineSharing() {
    Detail::PipelineCache<unsigned, std::shared_ptr<unsigned>, 2> cache;
    std::atomic<unsigned>                                         builds{};
    std::latch                                                    entered{1};
    std::promise<void>                                            permit;
    const auto wait    = permit.get_future().share();
    const auto request = [&] {
        return cache.Acquire(7u, [&] {
            if (++builds == 1) {
                entered.count_down();
            }
            wait.wait();
            return std::make_shared<unsigned>(7);
        });
    };
    auto first = std::async(std::launch::async, request);
    entered.wait();
    auto       second = std::async(std::launch::async, request);
    const auto make   = [] { return std::make_shared<unsigned>(8); };
    auto independent  = std::async(std::launch::async, [&] { return cache.Acquire(8u, make); });
    const auto state  = independent.wait_for(std::chrono::seconds(2));
    permit.set_value();
    const auto held = first.get();
    Check(
        state == std::future_status::ready && held == second.get() && builds == 1,
        "Simultaneous pipeline builds were duplicated or serialized");
    const auto other = independent.get();
    static_cast<void>(request());
    static_cast<void>(cache.Acquire(9u, make));
    Check(
        request() == held && cache.Acquire(8u, make) != other && *held == 7,
        "Cache pressure discarded a recent variant or invalidated a job");
    bool failed = false;
    try {
        static_cast<void>(cache.Acquire(
            10u, []() -> std::shared_ptr<unsigned> { throw std::runtime_error("failed build"); }));
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Check(failed && *cache.Acquire(10u, make) == 8, "A failed build poisoned the pipeline cache");
}

/**
 * @brief Verify recency, stable resident addresses and ownership transfer at frame boundaries.
 * @throws std::runtime_error For an unexpected eviction or a failed rollback.
 */
void CheckPipelineLru() {
    Detail::PipelineLru<unsigned, std::unique_ptr<unsigned>> cache;
    auto&                                                    first = cache.Use(1);
    first                                                          = std::make_unique<unsigned>(1);
    cache.Use(2)                                                   = std::make_unique<unsigned>(2);
    Check(cache.UseIfPresent(1) == &first, "Cache hit replaced a live slot");
    Check(!cache.UseIfPresent(3) && cache.Size() == 2, "Lookup inserted an empty PSO");
    cache.Use(3) = std::make_unique<unsigned>(3);
    std::unique_ptr<unsigned> retired;
    cache.Trim(2, [&](auto& pipeline) noexcept { retired = std::move(pipeline); });
    Check(
        retired && *retired == 2 && !cache.Find(2) && cache.Find(1) == &first && cache.Size() == 2,
        "Wrong pipeline was retired");
    static_cast<void>(cache.Use(4));
    cache.Erase(4);
    Check(!cache.Find(4) && cache.Size() == 2, "Failed pipeline build leaked a cache entry");
    unsigned released = 0;
    cache.Trim(0, [&](auto& pipeline) noexcept { released += *pipeline; });
    Check(!cache.Size() && released == 4, "Zero budget did not retire all programs");
}

/**
 * @brief Rewire a live graph while changing camera projection and pose.
 * @param renderer Initialized 48 by 32 offscreen target.
 * @param encoded True for the sRGB output of the WebGPU canvas.
 * @throws std::runtime_error If a camera value is stale or a new pipeline is created.
 */
template <typename Target>
void CheckCameraEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera parallel{-1.5f, 1.5f, 1, -1};
    PerspectiveCamera  perspective{glm::degrees(2.f * std::atan(1.f / 3.f)), 1.5f};
    ShaderGraph        graph;
    const auto [direction, depth, distance] = graph.CameraData();
    const auto [x, y, z]                    = graph.SplitXyz(direction);
    const auto measure                      = graph.Multiply(depth, 0.125f);
    const auto output                       = graph.EmissionNode(graph.Rgb(
        graph.Math("MULTIPLY_ADD", x, 0.5f, 0.5f),
        graph.Math("MULTIPLY_ADD", y, 0.5f, 0.5f),
        measure));
    graph.Disconnect(measure, "value");
    graph.Connect(depth, measure, "value");
    const auto original = graph.Compile(output);
    graph.Connect(depth, measure, "value");
    Reject([&] { graph.Connect(measure, measure, "value"); });
    Reject([&] { graph.Connect(ShaderLink{depth.first, "missing"}, measure, "value"); });
    Check(
        graph.Compile(output).shader_program_ == original.shader_program_,
        "Rejected or repeated camera link invalidated a live snapshot");
    const auto mesh = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(6, 6), original);
    parallel.position_.Set(0, 0, 3);
    const auto initial = renderer.RenderToImage(scene, parallel);
    const auto warm    = renderer.ForwardPipelineBuildCount();
    const auto code    = [&](float value) {
        if (encoded) {
            value = 1.055f * std::pow(value, 1.f / 2.4f) - 0.055f;
        }
        return int(std::lround(255.f * value));
    };
    for (unsigned i = 0; i < 8; ++i) {
        const bool  useDistance = i & 1;
        const bool  useLens     = i & 2;
        const float range       = i & 4 ? 4.f : 3.f;
        const float scale       = i & 4 ? 0.19f : 0.125f;
        const auto& socket      = useDistance ? distance : depth;
        graph.Connect(socket, measure, "value");
        graph.Set(measure, "b", scale);
        mesh->SetMaterial(graph.Compile(output));
        Camera& active =
            useLens ? static_cast<Camera&>(perspective) : static_cast<Camera&>(parallel);
        active.position_.Set(0.125f, -0.25f, range);
        active.up_.Set(0, -1, 0);
        const auto span  = (useLens ? range / 3.f : 1.f) / 16.f;
        const auto frame = renderer.RenderToImage(scene, active);
        Check(frame.pixels_.size() == 48 * 32 * 4, "Unexpected camera diagnostic extent");
        for (int j = 0; j < 32; ++j) {
            for (int k = 0; k < 48; ++k) {
                const glm::vec3 point{(float(k) - 23.5f) * span, (15.5f - float(j)) * span, range};
                const auto      delta   = glm::length(point);
                const auto      dir     = point / delta;
                const auto      offset  = 4 * (48 * j + k);
                const auto      matches = [&](int channel, float value) {
                    return std::abs(int(frame.pixels_[offset + channel]) - code(value)) <= 1;
                };
                Check(
                    matches(0, 0.5f * dir.x + 0.5f) && matches(1, 0.5f * dir.y + 0.5f) &&
                        matches(2, scale * (useDistance ? delta : range)),
                    "Camera Data raster coordinates");
            }
        }
    }
    mesh->SetMaterial(original);
    parallel.position_.Set(0, 0, 3);
    parallel.up_.Set(0, 1, 0);
    Check(
        initial.pixels_ == renderer.RenderToImage(scene, parallel).pixels_ &&
            warm == renderer.ForwardPipelineBuildCount(),
        "Camera rewires changed snapshot or rebuilt pipeline");
    std::cout << "Camera Data live graph, 8 edits, 0 rebuilds\n";
}

/**
 * @brief Rewire an unknown geometry input after the first scene draw and restore its snapshot.
 * @param renderer Offscreen target shared with the camera and closure tests.
 * @param encoded True for sRGB presentation.
 * @throws std::runtime_error If a socket is stale, misoriented or causes a pipeline rebuild.
 */
template <typename Target>
void CheckGeometryEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    const auto          plane = std::make_shared<PlaneGeometry>(6, 6);
    std::array<Vec3, 4> normals;
    normals.fill({0.6f, 0, 0.8f});
    plane->SetNormals(normals);
    ShaderGraph graph;
    const auto  mesh = scene.CreateChild<Mesh>(plane, graph.Emission({0.7f, 0.2f, 0.3f}));
    mesh->position_.Set(0, 0, 0.375f);
    (void)renderer.RenderToImage(scene, camera);
    const auto hit      = graph.Geometry();
    const auto root     = graph.EmissionNode(hit.normal_);
    const auto original = graph.Compile(root);
    mesh->SetMaterial(original);
    const auto       first  = renderer.RenderToImage(scene, camera);
    const auto       warm   = renderer.ForwardPipelineBuildCount();
    const auto       facing = graph.Facing(0.5f, hit.normal_);
    const std::array links{
        hit.position_, hit.normal_, hit.true_normal_, hit.incoming_, hit.backfacing_, facing};
    const auto code = [&](float v) {
        v = std::clamp(v, 0.f, 1.f);
        if (encoded) {
            v = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
        }
        return int(std::lround(255.f * v));
    };
    for (unsigned i = 0; i < 2 * links.size(); ++i) {
        const auto  field = i % links.size();
        const bool  back  = i >= links.size();
        const float gain  = back ? 0.625f : 0.5f;
        if (links[field] == facing) {
            graph.Connect(back ? hit.true_normal_ : hit.normal_, facing.first, "normal");
        }
        graph.Connect(links[field], root, "color");
        graph.Set(root, "strength", gain);
        mesh->SetMaterial(graph.Compile(root));
        mesh->rotation_.Set(0, back ? std::numbers::pi_v<float> : 0.f, 0);
        const auto frame = renderer.RenderToImage(scene, camera);
        Check(frame.pixels_.size() == 48 * 32 * 4, "Unexpected geometry diagnostic extent");
        for (int j = 0; j < 32; ++j) {
            for (int k = 0; k < 48; ++k) {
                const glm::vec3  p{(float(k) - 23.5f) / 16.f, (15.5f - float(j)) / 16.f, 0.375f};
                const glm::vec3  axis{0, 0, 1};
                const std::array expected{
                    p,
                    glm::vec3{0.6f, 0, 0.8f},
                    axis,
                    axis,
                    glm::vec3{float(back)},
                    glm::vec3{back ? 0.f : 0.2f}
                };
                for (int channel = 0; channel < 3; ++channel) {
                    const int sample = frame.pixels_[4 * (48 * j + k) + channel];
                    Check(
                        std::abs(sample - code(gain * expected[field][channel])) <= 1,
                        "Geometry raster value differs at socket " + links[field].second);
                }
            }
        }
    }
    mesh->SetMaterial(original);
    mesh->rotation_.Set(0, 0, 0);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == first.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Geometry edits changed a snapshot or rebuilt the warm pipeline");
    /*
     * The normal-map variant may use a different layout. Measure the
     * socket-only sequence above separately from this frame comparison.
     */
    mesh->SetMaterial(MappedGeometry());
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == first.pixels_,
        "Branch normal map changed the Geometry normal");
    std::cout << "Geometry live graph, 12 edits, 0 rebuilds\n";
}

/**
 * @brief Rewire mesh inputs after the first draw and change triangle order between replays.
 * @param renderer Offscreen raster target using one sample per pixel.
 * @param encoded Whether readback applies the sRGB transfer function.
 * @throws std::runtime_error For a stale attribute, mutated snapshot or extra pipeline build.
 */
template <typename Target>
void CheckAttributeEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    ShaderGraph graph;
    const auto  triangle = AttributeTriangle();
    const auto  mesh     = scene.CreateChild<Mesh>(triangle, graph.Emission({0.12f, 0.25f, 0.5f}));
    const auto  baseline = renderer.RenderToImage(scene, camera);
    const auto  snapshot = Geometry::Snapshot(triangle);
    const auto  expanded = Geometry::CornerSnapshot(snapshot);
    Check(
        expanded == Geometry::CornerSnapshot(snapshot) && expanded->Indices().empty(),
        "Unchanged mesh did not reuse expanded corners");
    const auto hit  = graph.Geometry();
    const auto root = graph.EmissionNode(hit.normal_);
    mesh->SetMaterial(graph.Compile(root));
    (void)renderer.RenderToImage(scene, camera);
    const auto       warm = renderer.ForwardPipelineBuildCount();
    const std::array links{hit.parametric_, hit.tangent_, hit.pointiness_, hit.random_per_island_};
    for (unsigned pass = 0; pass < 2; ++pass) {
        if (pass) {
            triangle->SetIndices(std::array<std::uint32_t, 3>{2, 1, 0});
            const auto changed = Geometry::CornerSnapshot(Geometry::Snapshot(triangle));
            Check(
                changed != expanded && expanded->Vertices()[0].position_.x_ == -2 &&
                    changed->Vertices()[0].position_.x_ == 6,
                "Corner snapshot lost its mesh version");
        }
        const auto gain = pass ? 0.375f : 0.875f;
        for (unsigned index = 0; index < links.size(); ++index) {
            graph.Connect(links[index], root, "color");
            graph.Set(root, "strength", gain);
            mesh->SetMaterial(graph.Compile(root));
            const auto image = renderer.RenderToImage(scene, camera);
            Check(image.pixels_.size() == 48 * 32 * 4, "Unexpected mesh attribute extent");
            for (int i = 0; i < 48 * 32; ++i) {
                const float      x = (float(i % 48) - 23.5f) / 16.f;
                const float      y = (15.5f - float(i / 48)) / 16.f;
                const float      b = (x + 2.f) / 8.f, c = (y + 2.f) / 8.f;
                const std::array expected{
                    pass ? glm::vec3{b, c, 0}
                      : glm::vec3{1.f - b - c, b, 0},
                    glm::normalize(glm::vec3{2.f - y, x - 2.f, 0}
                      ),
                    glm::vec3{0.5f},
                    glm::vec3{}
                };
                for (int k = 0; k < 3; ++k) {
                    auto v = std::max(0.f, gain * expected[index][k]);
                    if (encoded) {
                        v = v <= 0.0031308f ? v * 12.92f
                                            : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
                    }
                    const auto code   = std::lround(v * 255.f);
                    const int  actual = image.pixels_[4 * i + k];
                    if (std::abs(actual - code) > 1) {
                        throw std::runtime_error(
                            "Mesh " + links[index].second + " pixel " + std::to_string(i) +
                            " expected " + std::to_string(code) + " got " + std::to_string(actual));
                    }
                }
            }
        }
    }
    mesh->SetMaterial(graph.Emission({0.12f, 0.25f, 0.5f}));
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == baseline.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Mesh input edits changed the baseline or rebuilt a warm pipeline");
    std::cout << "Mesh attributes live graph, 8 edits, 0 rebuilds\n";
}

/**
 * @brief Verify attribute domains, sparse overrides and immutable captures.
 * @throws std::runtime_error If a name, instance or snapshot aliases a later edit.
 */
void CheckNamedAttributeCapture() {
    Scene              scene;
    OrthographicCamera camera{-3, 3, 2, -2};
    camera.position_.Set(0, 0, 4);
    scene.attributes_.Set("Gain", 0.25f);
    Reject([&] { scene.attributes_.Set("", 1.f); });
    Reject([&] { scene.attributes_.Set("Gain", std::numeric_limits<float>::infinity()); });
    ShaderGraph graph;
    Reject([&] { (void)graph.Attribute("Gain", "MATERIAL"); });
    Reject([&] { (void)graph.Attribute(std::string_view{"A\0B", 3}); });
    const auto object = graph.Attribute("Gain", "OBJECT");
    const auto placed = graph.Attribute("Gain", "INSTANCER");
    const auto layer  = graph.Attribute("Gain", "VIEW_LAYER");
    Reject([&] { (void)graph.Bake(object.color_.first, object.color_.second); });
    const auto display = graph.Emission(graph.Rgb(object.factor_, placed.factor_, layer.factor_));
    Check(!display.ForwardGraph(), "Uniform attributes duplicated the compiled surface");
    ShaderGraph stream;
    const auto  uv = stream.Attribute("Detail");
    Check(
        stream.Emission({1, 1, 1}, uv.factor_).ForwardGraph(),
        "A named UV lost its separate forward scalar conversion");
    const auto plane = std::make_shared<PlaneGeometry>(2, 2);
    const auto mesh  = scene.CreateChild<InstancedMesh>(plane, display, 2);
    mesh->attributes_.Set("Gain", glm::vec3{0.25f, 0.5f, 0.75f});
    mesh->AttributesAt(1).Set("Gain", 0.875f);
    Reject([&] { (void)mesh->AttributesAt(2); });
    Check(!mesh->FindAttributesAt(0), "Reading an untouched instance allocated properties");
    const auto first = Detail::CaptureTraceScene(scene, camera, {});
    Check(
        mesh->AttributesAt(1).Remove("Gain") && !mesh->AttributesAt(1).Remove("Gain"),
        "Removing a named property changed another key");
    scene.attributes_.Set("Gain", 0.625f);
    mesh->attributes_.Set("Gain", 0.125f);
    scene.override_material_ = std::make_shared<MeshMaterial>(display);
    const auto second        = Detail::CaptureTraceScene(scene, camera, {});
    Check(first.draws_.size() == 2 && second.draws_.size() == 2, "Missing property instances");
    const auto read = [](const Detail::Draw& draw) {
        const auto& response = draw.Material().Standard()->view_response_;
        return response->Evaluate(Detail::ViewResponse::EMISSION, {0, 0, 1}, {0, 0, 1}, true, 1.f);
    };
    Check(
        read(first.draws_[0]) == glm::vec3{0.5f, 0.5f, 0.25f} &&
            read(first.draws_[1]) == glm::vec3{0.5f, 0.875f, 0.25f} &&
            read(second.draws_[0]) == glm::vec3{0.125f, 0.125f, 0.625f} &&
            read(second.draws_[1]) == read(second.draws_[0]),
        "Named attributes lost an override, fallback or frozen value");

    /*
     * Six independent names exceed the inline table. Object properties
     * remain common to the two placements even after an override.
     */
    scene.override_material_.reset();
    ShaderGraph wide;
    auto        sum = wide.Attribute("Gain", "OBJECT").factor_;
    for (unsigned i = 0; i < 5; ++i) {
        const auto name = "Term" + std::to_string(i);
        mesh->attributes_.Set(name, 0.125f);
        sum = wide.Sum(sum, wide.Attribute(name, "OBJECT").factor_);
    }
    mesh->SetMaterial(wide.Emission({1, 1, 1}, sum));
    const auto third = Detail::CaptureTraceScene(scene, camera, {});
    Check(
        third.draws_.size() == 2 && read(third.draws_[0]) == glm::vec3{0.75f},
        "Large attribute table lost a live uniform");
}

/**
 * @brief Verify live unit selection and engine-specific boundaries on one surface sample.
 * @throws std::runtime_error If a snapshot changes or an invalid use is accepted.
 */
void CheckWireframeField() {
    ShaderGraph graph;
    const auto  wire = graph.Wireframe(0.25f);
    Reject([&] { (void)graph.Bake(wire.first, wire.second, {2, 2}); });
    Reject([&] { (void)graph.CompileEnvironment(graph.BackgroundNode(wire)); });
    const auto output = graph.EmissionNode({1.f, 0.5f, 0.1f}, wire);
    const auto world  = graph.Compile(output);
    graph.SetProperty(wire.first, "usePixelSize", true);
    const auto pixel = graph.Compile();
    graph.Set(wire.first, "size", -0.25f);
    const auto negative = graph.Compile();

    Detail::ShadingPoint point;
    point.wire_width_ = {0.25f, 0.125f};
    const auto mask   = [&](const MeshMaterial& material) {
        const auto* surface = material.Standard();
        Check(
            surface && surface->view_response_ &&
                (Detail::GeometryFields(surface) & Detail::kWireframeField),
            "Missing surface wireframe input");
        return surface->view_response_
            ->Evaluate(
                Detail::ViewResponse::EMISSION,
                point.normal_,
                point.normal_,
                true,
                1.f,
                {},
                {},
                point)
            .x;
    };
    Check(
        world.ForwardGraph() && pixel.ForwardGraph() && negative.ForwardGraph(),
        "Missing forward wireframe threshold");
    Check(
        mask(world) == 0.f && mask(*world.ForwardGraph()) == 1.f && mask(pixel) == 1.f &&
            mask(*pixel.ForwardGraph()) == 1.f && mask(negative) == 1.f &&
            mask(*negative.ForwardGraph()) == 0.f,
        "Wrong wireframe edge, units or immutable snapshot");
}

/**
 * @brief Resolve UV names once per placement while preserving earlier snapshots.
 * @throws std::runtime_error If validation, layer matching or direction transformation fails.
 */
void CheckTangentCapture() {
    ShaderGraph graph;
    Reject([&] { (void)graph.Tangent("W"); });
    Reject([&] { (void)graph.UvTangent(std::string_view{"A\0B", 3}); });
    const auto plane = std::make_shared<PlaneGeometry>(2, 2);
    Reject([&] { plane->SetUvLayerName(std::string_view{"A\0B", 3}); });
    plane->SetUvLayerName("Brush");
    const auto tangent = graph.UvTangent("Brush");
    const auto display = graph.Emission(graph.VectorMath("ADD", tangent, glm::vec3{0.125f}));
    Check(
        (Detail::ObjectDemand(display, false) & Detail::kPlacementFields) != 0 &&
            Detail::ObjectDemand(display, true) == Detail::ObjectBit(Detail::ObjectField::UV_LAYER),
        "A path tangent matrix disabled forward instance batching");
    Scene              scene;
    OrthographicCamera camera{-2, 2, 2, -2};
    camera.position_.Set(0, 0, 4);
    const auto mesh = scene.CreateChild<InstancedMesh>(plane, display, 2);
    for (unsigned i = 0; i < 2; ++i) {
        auto placement = mesh->GetMatrixAt(i);
        placement[0]   = float(i + 2);
        mesh->SetMatrixAt(i, placement);
    }

    /*
     * Renaming a mesh must not invalidate a queued frame or change the
     * shader layout. An unmatched path attribute contributes zero.
     */
    const auto first = Detail::CaptureTraceScene(scene, camera, {});
    plane->SetUvLayerName("Detail");
    scene.override_material_ = std::make_shared<MeshMaterial>(display);
    const auto second        = Detail::CaptureTraceScene(scene, camera, {});
    Check(first.draws_.size() == 2 && second.draws_.size() == 2, "Missing tangent instances");
    for (unsigned i = 0; i < 2; ++i) {
        const float          sx = float(i + 2);
        Detail::ShadingPoint point;
        point.normal_     = {0, 0, 1};
        point.uv_tangent_ = {sx, 1, 0, 1};
        const auto read   = [&](const Detail::Draw& draw) {
            const auto& response = draw.Material().Standard()->view_response_;
            return response->Evaluate(
                Detail::ViewResponse::EMISSION,
                point.normal_,
                point.normal_,
                true,
                1.f,
                {},
                {},
                point);
        };
        const auto expected = glm::normalize(glm::vec3{1.f / sx, 1.f, 0.f}) + glm::vec3{0.125f};
        Check(
            first.draws_[i].geometry_->UvLayerName() == "Brush" &&
                second.draws_[i].geometry_->UvLayerName() == "Detail" &&
                glm::length(read(first.draws_[i]) - expected) < 1.e-6f &&
                read(second.draws_[i]) == glm::vec3{0.125f},
            "Stale tangent name or placement matrix");
    }
}

/**
 * @brief Check immutable UV frames across edits, overrides and degenerate UV charts.
 * @throws std::runtime_error If a draw changes the source or reuses a stale tangent.
 */
void CheckVectorOffsetCapture() {
    ShaderGraph graph;
    Reject([&] { (void)graph.VectorDisplacement(1.f, 0.f, 1.f, "CAMERA"); });
    const auto plane = std::make_shared<PlaneGeometry>(2, 2);
    const auto first = Geometry::TangentSnapshot(plane);
    Check(
        first != plane && first == Geometry::TangentSnapshot(plane) &&
            plane->Vertices().front().tangent_sign_ == 0 &&
            first->Vertices().front().tangent_sign_ == -1 &&
            first->Vertices().front().tangent_.x_ == 1,
        "Invalid cached primary UV frame");

    /*
     * Apply the graph after the authored surface has been captured. The
     * same cached geometry must be usable for an override and a later draw.
     */
    Scene      scene;
    const auto mesh          = scene.CreateChild<Mesh>(plane, MeshBasicMaterial{});
    scene.override_material_ = std::make_shared<MeshMaterial>(
        graph.Emission(graph.VectorDisplacement({0.5f, 0.25f, 0.75f}, 0.f, 1.f)));
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 3);
    const auto original = Detail::CaptureTraceScene(scene, camera, {});
    Check(
        original.draws_.size() == 1 && original.draws_.front().geometry_ == first,
        "Material override missed the derived tangent stream");
    for (auto& vertex : plane->EditVertices()) {
        vertex.uv_ = {};
    }
    plane->MarkNeedsUpdate();
    const auto flat = Geometry::TangentSnapshot(plane);
    Check(
        flat != first && flat->Vertices().front().tangent_sign_ == 0 &&
            original.draws_.front().geometry_->Vertices().front().tangent_sign_ == -1,
        "Collapsed UVs reused a previous frame or modified a queued draw");
    for (auto& vertex : plane->EditVertices()) {
        vertex.tangent_      = {0, 1, 0};
        vertex.tangent_sign_ = 1;
    }
    plane->MarkNeedsUpdate();
    const auto authored = Geometry::Snapshot(plane);
    Check(Geometry::TangentSnapshot(authored) == authored, "Authored tangent was overwritten");
}

/**
 * @brief Preserve a signed UV distance independently of the live frame.
 * @throws std::runtime_error For a lost sign, saturated gain or stale map.
 */
void CheckDisplacementField() {
    /*
     * The four texel centers yield exactly representable values. Reusing
     * one image for both variants must not include the per-hit normal.
     */
    ShaderGraph graph;
    graph.SetBakeSize({4, 4});
    const auto uv       = graph.Add(NodeKind::UV_MAP);
    const auto axes     = graph.SplitXyz(ShaderLink{uv, "uv"});
    const auto gradient = graph.Add(
        NodeKind::GRADIENT,
        {
            {"vector", ShaderLink{uv, "uv"}}
    });
    const auto delta = graph.Displacement(
        ShaderLink{gradient, "value"},
        0.5f,
        graph.ObjectInfo().alpha_,
        "OBJECT",
        graph.Geometry().normal_);
    const auto surface = graph.EmissionNode(delta);
    const auto initial = graph.Compile(surface);
    const auto map     = initial.Standard()->emissive_map_;
    const auto sample  = [](const Texture& field) {
        return Detail::SampleMaterialTexture(field, {0.125f, 0.125f}).x;
    };
    Check(
        map && sample(*map) == -0.375f && initial.ForwardGraph() &&
            initial.ForwardGraph()->Standard()->emissive_map_ == map,
        "Displacement lost its signed shared height field");

    /*
     * Edit an upstream numeric input and change the scale to a second
     * varying socket. Earlier frames must retain their original samples.
     */
    graph.Set(delta.first, "midlevel", 0.25f);
    graph.Connect(axes[1].first, axes[1].second, delta.first, "scale");
    const auto next   = graph.Compile(surface);
    const auto scaled = next.Standard()->emissive_map_;
    Check(
        scaled && scaled != map && sample(*scaled) == -0.015625f && sample(*map) == -0.375f,
        "UV scale edit changed an older displacement snapshot");
}

/**
 * @brief Check inverse-transpose normals, camera movement and immutable instance snapshots.
 * @throws std::runtime_error For an invalid conversion, allocation or detached placement.
 */
void CheckTransformCapture() {
    ShaderGraph graph;
    Reject([&] { (void)graph.Displacement(1.f, 0.f, 1.f, "CAMERA"); });
    Reject([&] { (void)graph.VectorTransform(1.f, "SCREEN"); });
    Reject([&] { (void)graph.VectorTransform(1.f, "WORLD", "WORLD", "TANGENT"); });
    const auto normal  = graph.VectorTransform({1, 1, 0}, "OBJECT", "CAMERA", "NORMAL");
    const auto point   = graph.VectorTransform({0, 0, 0}, "OBJECT", "CAMERA", "POINT");
    const auto local   = graph.VectorTransform({2, 0, 0}, "WORLD", "OBJECT", "POINT");
    const auto display = graph.Emission(
        graph.Rgb(graph.SplitXyz(normal)[0], graph.SplitXyz(point)[2], graph.SplitXyz(local)[0]));
    const auto original = display.Standard()->view_response_;
    Check(
        display.ForwardGraph() && original &&
            display.ForwardGraph()->Standard()->view_response_ != original,
        "Normal transformation did not retain separate shading variants");

    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 4);
    const auto mesh =
        scene.CreateChild<InstancedMesh>(std::make_shared<PlaneGeometry>(1, 1), display, 2);
    for (unsigned i = 0; i < 2; ++i) {
        auto placement = mesh->GetMatrixAt(i);
        placement[0]   = float(i + 2);
        placement[12]  = float(i);
        placement[14]  = 0.25f * float(i);
        mesh->SetMatrixAt(i, placement);
    }
    const TraceOptions options{
        .size_ = {16, 16},
          .samples_per_pixel_ = 1, .max_bounces_ = 0
    };
    const auto first    = Detail::CaptureTraceScene(scene, camera, options);
    camera.position_.z_ = 6;
    mesh->position_.x_  = 0.5f;
    mesh->SetMaterial(MeshBasicMaterial{});
    scene.override_material_ = std::make_shared<MeshMaterial>(display);
    const auto second        = Detail::CaptureTraceScene(scene, camera, options);
    Check(first.draws_.size() == 2 && second.draws_.size() == 2, "Missing transform instances");
    for (unsigned i = 0; i < 2; ++i) {
        const float sx   = float(i + 2);
        const auto  read = [&](const Detail::Draw& draw) {
            const auto& response = draw.Material().Standard()->view_response_;
            Check(
                Detail::ProgramKey{0, original} == Detail::ProgramKey{0, response},
                "Matrix coefficients entered the shader key");
            return response->Evaluate(
                Detail::ViewResponse::EMISSION, {0, 0, 1}, {0, 0, 1}, true, 1.f);
        };
        const auto  a        = read(first.draws_[i]);
        const auto  b        = read(second.draws_[i]);
        const float expected = 1.f / std::sqrt(1.f + sx * sx);
        Check(
            std::abs(a.x - expected) < 1.e-6f && std::abs(b.x - expected) < 1.e-6f,
            "Path normal did not use the inverse transpose");
        Check(
            a.y == 4.f - 0.25f * i && b.y == 6.f - 0.25f * i &&
                std::abs(a.z - (2.f - i) / sx) < 1.e-6f && std::abs(b.z - (1.5f - i) / sx) < 1.e-6f,
            "Camera or object placement leaked across snapshots");
    }
}

/**
 * @brief Animate a surface and replace its complete graph on a shared mesh.
 * @tparam Target Raster device providing linear readback and pipeline counters.
 * @param renderer Borrowed 1280 by 720 target.
 * @param toon Use a directional light and Toon closures instead of emissive edge bands.
 * @throws std::runtime_error If the image is stale or the first pipeline is rebuilt.
 */
template <typename Target>
void CheckSurfacePlayback(Target& renderer, bool toon) {
    using Clock               = std::chrono::steady_clock;
    constexpr unsigned kWidth = 1280, kHeight = 720, kWarmup = 12, kFrames = 120;
    Scene              scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    scene.SetMsaaSamples(1);
    scene.SetPostEffects({});
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    renderer.UseLinearOutput();
    OrthographicCamera camera{-320, 320, 180, -180};
    camera.position_.Set(0, 0, 3);

    /*
     * The camera maps a pixel to half a scene unit. Two independent pools
     * publish the same expression with different handles. At normal
     * incidence a sun of intensity pi cancels the diffuse normalization.
     */
    if (toon) {
        const auto sun =
            scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, std::numbers::pi_v<float>);
        sun->position_.Set(0, 0, 1);
    }
    std::array<ShaderGraph, 2>  graphs;
    std::array<ShaderNodeId, 2> controls{}, outputs{};
    for (unsigned slot = 0; slot < 2; ++slot) {
        auto& graph = graphs[slot];
        if (slot) {
            (void)graph.Geometry();
        }
        if (toon) {
            controls[slot] = graph.Add(NodeKind::NUMBER);
            graph.SetOutput(controls[slot], "value", 0.5f);
            const auto tint =
                graph.Multiply(ShaderLink{controls[slot], "value"}, graph.LightPath());
            outputs[slot] =
                graph.ToonNode(graph.Rgb(tint, graph.Math("SUBTRACT", 1.f, tint), 0.25f));
            continue;
        }
        const auto wire = graph.Wireframe();
        controls[slot]  = wire.first;
        outputs[slot]   = graph.EmissionNode(
            graph.Rgb(wire, graph.Math("SUBTRACT", 1.f, wire), graph.Wireframe(5.25f, true)));
    }
    const auto mesh = scene.CreateChild<Mesh>(
        std::make_shared<PlaneGeometry>(640, 360), graphs[0].Compile(outputs[0]));

    /*
     * Probe the outer edge away from the diagonal. The first sample uses
     * the original pool. Alternate pools after the first completed frame
     * so a cold miss on a structurally identical graph also fails the test.
     */
    std::array<double, kFrames> elapsed{}, edits{};
    std::uint64_t               builds{};
    double                      first{};
    for (unsigned i = 0; i < kWarmup + kFrames; ++i) {
        const unsigned slot   = i % 2;
        const bool     pixels = (i / 2) % 2 != 0;
        const float    width  = 0.29f + 0.37f * float(i % 25);
        const auto     begin  = Clock::now();
        auto&          graph  = graphs[slot];
        const float    amount = float(1 + i % 15) / 16.f;
        if (toon) {
            graph.SetOutput(controls[slot], "value", amount);
            graph.Set(outputs[slot], "size", amount);
            graph.Set(outputs[slot], "smooth", 1.f - amount);
            graph.SetProperty(
                outputs[slot], "component", std::string{pixels ? "GLOSSY" : "DIFFUSE"});
        } else {
            graph.Set(controls[slot], "size", width);
            graph.SetProperty(controls[slot], "usePixelSize", pixels);
        }
        mesh->SetMaterial(graph.Compile(outputs[slot]));
        const auto published = Clock::now();
        const auto frame     = renderer.RenderToImage(scene, camera);
        const auto end       = Clock::now();
        Check(frame.pixels_.size() == kWidth * kHeight * 4, "Incomplete surface playback");
        for (unsigned row = 0; row < 12; ++row) {
            const auto* rgb = frame.pixels_.data() + 4 * (row * kWidth + kWidth / 2);
            if (toon) {
                const int red = int(std::lround(255.f * amount));
                Check(
                    std::abs(int(rgb[0]) - red) <= 1 && std::abs(int(rgb[1]) - (255 - red)) <= 1 &&
                        std::abs(int(rgb[2]) - 64) <= 1,
                    "Forward Toon did not preserve the animated diffuse color");
                continue;
            }
            const float center = float(row) + 0.5f;
            /*
             * A full-screen rectangle has two varying weights on each axis.
             * Derive the raster threshold at the horizontal edge analytically.
             */
            constexpr float kRate    = 1.f / (1.41421356237f * (1.f / kWidth + 1.f / kHeight));
            const float     bary     = center / kHeight;
            const float     required = pixels ? 3.f * center : 2.f * kRate * bary * (1.f - bary);
            const int       edge     = required <= width ? 255 : 0;
            Check(
                rgb[0] == edge && rgb[1] == 255 - edge && rgb[2] == (row < 2 ? 255 : 0),
                "Animated wire width does not match pixel coverage");
        }
        const double time = std::chrono::duration<double, std::milli>(end - begin).count();
        if (!i) {
            builds = renderer.ForwardPipelineBuildCount();
            first  = time;
        }
        if (i >= kWarmup) {
            elapsed[i - kWarmup] = time;
            edits[i - kWarmup] =
                std::chrono::duration<double, std::micro>(published - begin).count();
        }
    }
    Check(renderer.ForwardPipelineBuildCount() == builds, "Surface edit rebuilt the pipeline");
    std::cout << (toon ? "Toon" : "Wireframe") << " 1280x720 warmup " << kWarmup << " first "
              << first << " builds " << builds << " rebuilds 0\n";
    for (unsigned i = 0; i < kFrames; ++i) {
        std::cout << (toon ? "Toon" : "Wire") << " frame " << i << ' ' << elapsed[i] << ' '
                  << edits[i] << '\n';
    }
}

/**
 * @brief Verify separate camera and lighting fields while timing live World Output edits.
 * @tparam Target Raster target with linear readback and pipeline counters.
 * @param renderer Borrowed 1280 by 720 device.
 * @throws std::runtime_error For stale color, unexpected IBL reuse or a rebuilt pipeline.
 */
template <typename Target>
void CheckWorldPlayback(Target& renderer) {
    using Clock               = std::chrono::steady_clock;
    constexpr unsigned kWidth = 1280, kHeight = 720, kWarmup = 12, kFrames = 120;

    /*
     * Expose sky on either side of a Lambert receiver. Only the environment
     * lights the receiver. Both the graph and geometry survive all edits.
     */
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    scene.SetMsaaSamples(1);
    scene.SetPostEffects({});
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    renderer.UseLinearOutput();
    OrthographicCamera camera{-16.f / 9, 16.f / 9, 1, -1};
    camera.position_.Set(0, 0, 3);
    ShaderGraph graph;
    const auto  surface = graph.Diffuse({0.625f, 0.625f, 0.625f});
    (void)scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(1, 1), surface);
    const auto light    = graph.BackgroundNode({0.875f, 0.125f, 0.0625f});
    const auto tint     = graph.BackgroundNode({1, 0, 0});
    const auto sky      = graph.AddShader(tint, graph.BackgroundNode({0, 0.25f, 0.5f}));
    const auto terminal = graph.WorldOutput(graph.MixShader(light, sky, graph.LightPath()));

    /*
     * Record both lighting states during warmup. Frame checks are outside
     * the timed interval. Changing only the sky must preserve the exact
     * incident atlas, the lit center pixel and the compiled mesh surface.
     */
    std::array<double, kFrames>       elapsed{}, edits{};
    std::array<std::array<int, 3>, 2> reference{};
    std::uint64_t                     warm{};
    double                            first{};
    for (unsigned i = 0; i < kWarmup + kFrames; ++i) {
        const unsigned state = (i / 6) % 2;
        const float    level = float(1 + i % 29) / 32.f;
        const auto     old   = scene.environment_;
        const auto     begin = Clock::now();
        if (i % 6 == 0) {
            graph.Set(
                light,
                "color",
                state == 0 ? Color{0.875f, 0.125f, 0.0625f} : Color{0.0625f, 0.125f, 0.875f});
        }
        graph.Set(tint, "strength", level);
        scene.SetWorld(graph.CompileWorld(terminal));
        const auto published = Clock::now();
        const auto image     = renderer.RenderToImage(scene, camera);
        const auto end       = Clock::now();
        Check(
            (old == scene.environment_) == (i % 6 != 0), "World cache invalidated the wrong field");
        Check(image.pixels_.size() == kWidth * kHeight * 4, "Invalid world playback frame");
        const auto pixel = [&](unsigned x) {
            const auto  offset = 4 * (kHeight / 2 * kWidth + x);
            const auto* rgb    = image.pixels_.data() + offset;
            return std::array<int, 3>{rgb[0], rgb[1], rgb[2]};
        };
        for (const auto x : {64u, 1152u}) {
            const auto rgb = pixel(x);
            Check(
                std::abs(rgb[0] - int(std::lround(255.f * level))) <= 1 &&
                    std::abs(rgb[1] - 64) <= 1 && std::abs(rgb[2] - 128) <= 1,
                "Camera received the wrong world");
        }
        const auto center = pixel(kWidth / 2);
        if (i == 0 || i == 6) {
            reference[state] = center;
        }
        Check(
            center == reference[state] && center[2 * state] > center[2 - 2 * state] + 16,
            "Camera sky leaked into the diffuse environment");
        const double ms = std::chrono::duration<double, std::milli>(end - begin).count();
        if (!i) {
            first = ms;
        }
        if (i + 1 == kWarmup) {
            warm = renderer.ForwardPipelineBuildCount();
        }
        if (i >= kWarmup) {
            elapsed[i - kWarmup] = ms;
            edits[i - kWarmup] =
                std::chrono::duration<double, std::micro>(published - begin).count();
        }
    }
    Check(renderer.ForwardPipelineBuildCount() == warm, "World edit rebuilt a pipeline");
    Check(
        graph.Compile().shader_program_ == surface.shader_program_,
        "World edit rebuilt a material");
    std::cout << "World Output 1280x720 warmup " << kWarmup << " first " << first << " builds "
              << warm << " rebuilds 0\n";
    for (unsigned i = 0; i < kFrames; ++i) {
        std::cout << "World frame " << i << ' ' << elapsed[i] << ' ' << edits[i] << '\n';
    }
}

/**
 * @brief Time a changing UV displacement at display resolution after pipeline warmup.
 * @tparam Target Native raster or Dawn target with synchronous image readback.
 * @param renderer Borrowed 1280 by 720 target.
 * @param operation Select scalar, named-attribute, tangent or vector displacement.
 * @throws std::runtime_error On stale phase data, a UV bake or a pipeline rebuild.
 */
template <typename Target>
void CheckDisplacementPlayback(Target& renderer, NodeKind operation) {
    const bool vectorOffset = operation == NodeKind::VECTOR_DISPLACEMENT;
    const bool tangent      = operation == NodeKind::TANGENT;
    const bool named        = operation == NodeKind::ATTRIBUTE;
    /*
     * A full-screen plane covers exactly one UV period. Emission exposes the
     * signed displacement without lighting, post effects or display encoding.
     */
    using Clock               = std::chrono::steady_clock;
    constexpr unsigned kWidth = 1280, kHeight = 720, kWarmup = 12, kFrames = 120;
    constexpr float    kPeriod = 2.f * std::numbers::pi_v<float>;
    Scene              scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    scene.SetMsaaSamples(1);
    scene.SetPostEffects({});
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    renderer.UseLinearOutput();
    OrthographicCamera camera{-16.f / 9, 16.f / 9, 1, -1};
    camera.position_.Set(0, 0, 3);
    ShaderGraph graph;
    const auto  uv =
        named ? graph.Attribute("UV0").vector_ : ShaderLink{graph.Add(NodeKind::UV_MAP), "uv"};
    const auto u     = graph.SplitXyz(uv)[0];
    const auto shift = named ? graph.Attribute("Even", "OBJECT").factor_ : ShaderLink{};
    const auto phase =
        graph.Math("MULTIPLY_ADD", u, kPeriod, named ? ShaderInput{shift} : ShaderInput{0.f});
    const auto height = graph.Math("MULTIPLY_ADD", graph.Math("COSINE", phase), 0.375f, 0.5f);
    const auto offset = [&] {
        if (vectorOffset) {
            return graph.VectorDisplacement(height, 0.5f, 1.f);
        }
        if (tangent) {
            return graph.Displacement(height, 0.5f, 1.f, "WORLD", graph.UvTangent());
        }
        return graph.Displacement(height, 0.5f, 1.f, "OBJECT", graph.ObjectInfo().color_);
    }();
    const auto output   = graph.EmissionNode(graph.VectorMath("ADD", offset, glm::vec3{0.5f}));
    const auto material = graph.Compile(output);
    Check(
        !material.Standard()->emissive_map_ && material.ForwardGraph() &&
            !material.ForwardGraph()->Standard()->emissive_map_,
        "An analytic height allocated a texture");
    const auto mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(32.f / 9, 2.f), material);
    mesh->object_color_ = {1, 0, 0, 1};

    /*
     * Include publication and synchronous GPU readback. Pixel assertions
     * and printing happen outside the measured intervals. Three probes
     * detect stale inputs and a flipped or missing horizontal UV axis.
     */
    std::array<double, kFrames> elapsed{}, edits{};
    std::uint64_t               warm{};
    double                      first{};
    for (unsigned i = 0; i < kWarmup + kFrames; ++i) {
        const float angle = kPeriod * float(i) / float(kFrames);
        const auto  begin = Clock::now();
        if (named) {
            /*
             * A stale slot would read the previous frame. Republish the
             * graph while keeping the connections and vertex format fixed.
             */
            const std::string name = i % 2 ? "Odd" : "Even";
            mesh->attributes_.Set(name, angle);
            graph.SetProperty(shift.first, "attributeName", name);
        } else {
            graph.Set(phase.first, "c", angle);
        }
        mesh->SetMaterial(graph.Compile(output));
        const auto published = Clock::now();
        const auto frame     = renderer.RenderToImage(scene, camera);
        const auto end       = Clock::now();
        Check(frame.pixels_.size() == kWidth * kHeight * 4, "Invalid height playback frame");
        for (const unsigned x : {64u, 385u, 972u}) {
            const float arg   = kPeriod * (float(x) + 0.5f) / float(kWidth) + angle;
            const auto  code  = int(std::lround(255.f * (0.5f + 0.375f * std::cos(arg))));
            const auto  index = 4 * (kHeight / 2 * kWidth + x);
            Check(
                std::abs(int(frame.pixels_[index]) - code) <= 1,
                "Animated displacement has an incorrect phase");
            if (tangent || named) {
                Check(
                    std::abs(int(frame.pixels_[index + 1]) - 128) <= 1 &&
                        std::abs(int(frame.pixels_[index + 2]) - 128) <= 1,
                    "Animated UV displacement leaked into the other axes");
            }
            if (vectorOffset) {
                /*
                 * The plane's UV frame maps tangent to +X, normal to +Z and
                 * bitangent to -Y. A scalar input drives all three equally.
                 */
                Check(
                    std::abs(int(frame.pixels_[index + 1]) - (255 - code)) <= 1 &&
                        std::abs(int(frame.pixels_[index + 2]) - code) <= 1,
                    "Animated vector displacement has an incorrect tangent frame");
            }
        }
        const double ms = std::chrono::duration<double, std::milli>(end - begin).count();
        if (i == 0) {
            first = ms;
        }
        if (i + 1 == kWarmup) {
            warm = renderer.ForwardPipelineBuildCount();
        }
        if (i >= kWarmup) {
            elapsed[i - kWarmup] = ms;
            edits[i - kWarmup] =
                std::chrono::duration<double, std::micro>(published - begin).count();
        }
    }
    Check(renderer.ForwardPipelineBuildCount() == warm, "Height animation rebuilt a pipeline");
    std::cout << (vectorOffset ? "Vector "
                  : tangent    ? "Tangent "
                  : named      ? "Attribute "
                               : "")
              << "Displacement 1280x720 warmup " << kWarmup << " first " << first << " builds "
              << warm << " rebuilds 0\n";
    for (unsigned i = 0; i < kFrames; ++i) {
        std::cout << "Height frame " << i << ' ' << elapsed[i] << ' ' << edits[i] << '\n';
    }
}

/**
 * @brief Rebind signed RGB offsets and mirrored UV frames on a single warm renderer.
 * @param renderer Device or canvas renderer under test.
 * @param encoded Whether readback contains sRGB code values.
 * @throws std::runtime_error For stale snapshots, incorrect channels or a rebuilt pipeline.
 */
template <typename Target>
void CheckVectorOffsetEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    ShaderGraph graph;
    const auto  offset    = graph.VectorDisplacement(0.5f, 0.5f, 0.5f);
    const auto  output    = graph.EmissionNode(graph.VectorMath("ADD", offset, glm::vec3{0.5f}));
    const auto  initial   = graph.Compile(output);
    const auto  plane     = std::make_shared<PlaneGeometry>(8, 4);
    const auto  mesh      = scene.CreateChild<Mesh>(plane, initial);
    const auto  reference = renderer.RenderToImage(scene, camera);
    const auto  primary   = renderer.ForwardPipelineBuildCount();

    /*
     * Vulkan can require a distinct fixed winding state for a reflected
     * instance. Warm that draw before varying any shader graph data.
     */
    mesh->scale_.Set(-1, 1, 1);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == reference.pixels_,
        "A reflection changed neutral vector displacement");
    const auto warm = renderer.ForwardPipelineBuildCount();
    Check(warm <= primary + 1, "A reflection created multiple winding pipelines");
    const auto code = [encoded](float value) {
        const float channel = encoded ? 1.055f * std::pow(value, 1.f / 2.4f) - 0.055f : value;
        return int(std::lround(255.f * channel));
    };

    /*
     * The standard plane stores V downwards. Reverse it halfway through
     * and reflect the instance independently to test both signs.
     */
    for (unsigned edit = 0; edit < 8; ++edit) {
        if (edit == 4) {
            for (auto& vertex : plane->EditVertices()) {
                vertex.uv_.y_ = 1.f - vertex.uv_.y_;
            }
            plane->MarkNeedsUpdate();
        }
        const float sx = edit % 2 ? -1.5f : 1.5f;
        const Color color{float(edit + 1) / 10.f, 0.75f, 0.25f};
        mesh->scale_.Set(sx, 1, 2);
        graph.Set(offset.first, "vector", color);
        mesh->SetMaterial(graph.Compile(output));
        const auto       frame = renderer.RenderToImage(scene, camera);
        const std::array expected{
            code(0.5f + (color.r_ - 0.5f) * 0.5f * sx),
            code(edit < 4 ? 0.625f : 0.375f),
            code(0.75f)};
        Check(frame.pixels_.size() >= 4, "Missing vector displacement readback");
        for (unsigned channel = 0; channel < expected.size(); ++channel) {
            Check(
                std::abs(int(frame.pixels_[channel]) - expected[channel]) <= 1,
                "Unexpected vector displacement channel " + std::to_string(channel) + " at edit " +
                    std::to_string(edit) + ", expected " + std::to_string(expected[channel]) +
                    " got " + std::to_string(frame.pixels_[channel]));
        }
        ShaderGraph replacement;
        const auto  other = replacement.VectorDisplacement(color, 0.5f, 0.5f);
        mesh->SetMaterial(
            replacement.Emission(replacement.VectorMath("ADD", other, glm::vec3{0.5f})));
        Check(
            renderer.RenderToImage(scene, camera).pixels_ == frame.pixels_,
            "Equivalent vector displacement graph from another pool changed the image");
    }
    mesh->scale_.Set(1, 1, 1);
    mesh->SetMaterial(initial);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == reference.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Vector displacement snapshot or PSO changed");
    std::cout << "Vector Displacement winding variants " << warm - primary << "\n";
    std::cout << "Vector Displacement live graph, 8 edits and 8 pool swaps, 0 rebuilds\n";
}

/**
 * @brief Replace a named stream with UV, color and missing data using one PSO.
 * @tparam Target Offscreen raster backend.
 * @param renderer Warm device with synchronous readback.
 * @param encoded Whether readback applies the sRGB transfer.
 * @throws std::runtime_error For stale channels, changed pixels or a pipeline rebuild.
 */
template <typename Target>
void CheckNamedAttributeEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    const auto plane = std::make_shared<PlaneGeometry>(4, 4);
    for (auto& vertex : plane->EditVertices()) {
        vertex.uv_ = {0.375f, 0.75f};
    }
    plane->MarkNeedsUpdate();
    std::array<Color, 4> colors;
    colors.fill({0.125f, 0.5f, 0.875f, 0.625f});
    plane->SetColors(colors, "Paint");
    const auto build = [](ShaderGraph& graph, std::string_view name) {
        const auto probe = graph.Attribute(name);
        const auto gain  = graph.Attribute("Gain", "OBJECT");
        const auto rgb   = graph.Rgb(probe.factor_, probe.alpha_, gain.factor_);
        return graph.Emission(rgb);
    };
    ShaderGraph original;
    const auto  snapshot = build(original, "Paint");
    const auto  mesh     = scene.CreateChild<Mesh>(plane, snapshot);
    mesh->attributes_.Set("Gain", 0.125f);
    const auto           first = renderer.RenderToImage(scene, camera);
    const auto           warm  = renderer.ForwardPipelineBuildCount();
    constexpr std::array names{"UV0", "Paint", "Gone", "Detail"};
    for (unsigned i = 0; i < 8; ++i) {
        const auto gain = float(i + 1) / 8.f;
        const auto name = std::string_view{names[i % 4]};
        plane->SetUvLayerName(i < 4 ? "UV0" : "Detail");
        mesh->attributes_.Set("Gain", gain);
        ShaderGraph replacement;
        mesh->SetMaterial(build(replacement, name));
        const auto frame = renderer.RenderToImage(scene, camera);
        Check(frame.pixels_.size() == 48 * 32 * 4, "Invalid attribute frame");
        const glm::vec3 expected{
            name == "Paint"                ? 0.5f
            : name == plane->UvLayerName() ? 0.375f
                                           : 0.f,
            name == "Paint" ? 0.625f : 1.f,
            gain};
        for (unsigned c = 0; c < 3; ++c) {
            const auto v    = expected[c];
            const auto code = encoded && v > 0 ? 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f : v;
            Check(
                std::abs(
                    int(frame.pixels_[4 * (48 * 16 + 24) + c]) - int(std::lround(255.f * code))) <=
                    1,
                "Attribute edit selected stale data");
        }
        Check(renderer.ForwardPipelineBuildCount() == warm, "Attribute swap rebuilt the pipeline");
    }
    mesh->SetMaterial(snapshot);
    mesh->attributes_.Set("Gain", 0.125f);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == first.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Attribute replay lost a snapshot");
    std::cout << "Named attributes, 8 edits and 8 pool swaps, 0 rebuilds\n";
}

/**
 * @brief Alternate named UV tangents under nonuniform scale without changing the PSO.
 * @tparam Target Real-time renderer with pixel readback.
 * @param renderer Warm raster device.
 * @param encoded Apply the display transfer function to expected values.
 * @throws std::runtime_error For a stale layer, incorrect frame or pipeline rebuild.
 */
template <typename Target>
void CheckTangentEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    ShaderGraph graph;
    const auto  flow   = graph.UvTangent("UV0");
    const auto  output = graph.EmissionNode(
        graph.VectorMath("MULTIPLY_ADD", flow, glm::vec3{0.375f}, glm::vec3{0.5f}));
    const auto plane = std::make_shared<PlaneGeometry>(4, 4);
    for (auto& vertex : plane->EditVertices()) {
        vertex.uv_.y_ += vertex.uv_.x_;
    }
    plane->MarkNeedsUpdate();
    const auto original = graph.Compile(output);
    const auto mesh     = scene.CreateChild<Mesh>(plane, original);
    const auto first    = renderer.RenderToImage(scene, camera);
    const auto warm     = renderer.ForwardPipelineBuildCount();

    /*
     * The local U derivative is (1,1,0) before normalization. Alternating
     * both names covers neither, either and both sides of a live rename.
     */
    for (unsigned edit = 0; edit < 8; ++edit) {
        const std::string name  = edit % 2 ? "Detail" : "UV0";
        const float       scale = 1.f + 0.25f * float(edit);
        plane->SetUvLayerName((edit / 2) % 2 ? "Detail" : "UV0");
        graph.SetProperty(flow.first, "uvMap", name);
        mesh->scale_.Set(scale, 1, 1);
        mesh->SetMaterial(graph.Compile(output));
        const auto frame    = renderer.RenderToImage(scene, camera);
        const auto expected = plane->UvLayerName() == name
                                  ? glm::normalize(glm::vec3{1.f / scale, 1.f, 0.f})
                                  : glm::vec3{1, 0, 0};
        Check(frame.pixels_.size() >= 4, "Missing tangent readback");
        for (unsigned lane = 0; lane < 3; ++lane) {
            const float linear = 0.5f + 0.375f * expected[lane];
            const float value  = encoded ? 1.055f * std::pow(linear, 1.f / 2.4f) - 0.055f : linear;
            const auto  pixel  = frame.pixels_[frame.pixels_.size() / 2 + lane];
            Check(
                std::abs(int(pixel) - int(std::lround(255.f * value))) <= 1,
                "Named tangent used the wrong layer or normal transform");
        }
        ShaderGraph other;
        mesh->SetMaterial(other.Emission(other.VectorMath(
            "MULTIPLY_ADD", other.UvTangent(name), glm::vec3{0.375f}, glm::vec3{0.5f})));
        Check(
            renderer.RenderToImage(scene, camera).pixels_ == frame.pixels_,
            "Tangent graph swap changed the selected layer");
    }
    plane->SetUvLayerName({});
    mesh->scale_.Set(1, 1, 1);
    mesh->SetMaterial(original);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == first.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Tangent snapshot or pipeline changed");
    /*
     * Translating the vertices along the view axis preserves the silhouette
     * and the tangent discontinuity at the center of the original mesh.
     */
    mesh->SetGeometry(RadialMorphPlane());
    mesh->SetMaterial(RadialMorphMaterial());
    const auto before = renderer.RenderToImage(scene, camera);
    const auto builds = renderer.ForwardPipelineBuildCount();
    mesh->SetMorphWeight(0, 1);
    const auto after = renderer.RenderToImage(scene, camera);
    Check(before.pixels_.size() == 48 * 32 * 4, "Missing radial tangent frame");
    const auto row = before.pixels_.size() / 2;
    Check(
        before.pixels_[row + 4 * 8 + 1] > before.pixels_[row + 4 * 40 + 1] + 96,
        "Radial tangent did not change direction at the mesh center");
    Check(before.pixels_ == after.pixels_, "Radial tangent moved with the morph");

    /*
     * Vulkan selects a different vertex program for deformed draws.
     * Count that first activation separately and revisit both resident
     * variants, including a nonzero to nonzero morph weight change.
     */
    const auto active = renderer.ForwardPipelineBuildCount();
    Check(active - builds <= 1, "First morph created multiple pipelines");
    for (const auto weight : {0.25f, 0.f, 0.75f, 1.f}) {
        mesh->SetMorphWeight(0, weight);
        Check(
            renderer.RenderToImage(scene, camera).pixels_ == before.pixels_,
            "Replaying the morph changed the radial tangent");
        Check(renderer.ForwardPipelineBuildCount() == active, "Morph replay rebuilt a pipeline");
    }
    std::cout << "Tangent morph variants " << active - builds << ", 4 replays, 0 rebuilds\n";
    std::cout << "Tangent live graph, 8 edits and 8 pool swaps, 0 rebuilds\n";
}

/**
 * @brief Edit height and space, swap pools and restore the original material.
 * @param renderer Borrowed native target with a bounded pipeline cache.
 * @param encoded True for a target using sRGB presentation.
 * @throws std::runtime_error For stale constants, snapshots or rebuilt pipelines.
 */
template <typename Target>
void CheckDisplacementEdits(Target& renderer, bool encoded) {
    /*
     * Cross the neutral height and vary the X scale. The
     * affine encoding retains negative displacements in an unsigned target.
     */
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    const auto declare = [](ShaderGraph& graph) {
        return graph.Displacement(0.5f, 0.5f, 0.5f, "OBJECT", graph.ObjectInfo().color_);
    };
    const auto surface = [](ShaderGraph& graph, const ShaderLink& delta) {
        return graph.EmissionNode(graph.VectorMath("ADD", delta, glm::vec3{0.5f}));
    };
    ShaderGraph graph;
    const auto  offset  = declare(graph);
    const auto  output  = surface(graph, offset);
    const auto  first   = graph.Compile(output);
    const auto  mesh    = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(8, 4), first);
    mesh->object_color_ = {0.5f, 0, 0, 1};
    const auto initial  = renderer.RenderToImage(scene, camera);
    const auto warm     = renderer.ForwardPipelineBuildCount();

    /*
     * A separate pool rebuilds the same expression with different node
     * handles. Both graphs must agree with the analytic linear result.
     */
    for (unsigned i = 0; i < 8; ++i) {
        const float       height = (float(i) + 0.5f) / 8.f;
        const float       sx     = 1.f + float(i) / 8.f;
        const float       red    = 0.5f + (height - 0.5f) * 0.5f * (i % 2 ? 1.f : sx);
        const float       value  = encoded ? 1.055f * std::pow(red, 1.f / 2.4f) - 0.055f : red;
        const int         code   = int(std::lround(255.f * value));
        const std::string space  = i % 2 ? "WORLD" : "OBJECT";
        mesh->scale_.Set(sx, 1, 1);
        graph.Set(offset.first, "height", height);
        graph.SetProperty(offset.first, "space", space);
        mesh->SetMaterial(graph.Compile(output));
        const auto  frame = renderer.RenderToImage(scene, camera);
        ShaderGraph replacement;
        const auto  other =
            replacement.Displacement(height, 0.5f, 0.5f, space, replacement.ObjectInfo().color_);
        mesh->SetMaterial(replacement.Compile(surface(replacement, other)));
        Check(
            !frame.pixels_.empty() && std::abs(int(frame.pixels_.front()) - code) <= 1 &&
                renderer.RenderToImage(scene, camera).pixels_ == frame.pixels_,
            "Displacement edit or pool replacement used stale height data");
    }
    mesh->scale_.Set(1, 1, 1);
    mesh->SetMaterial(first);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == initial.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Displacement changed an old snapshot or rebuilt a pipeline");
    std::cout << "Displacement live graph, 8 edits and 8 pool swaps, 0 rebuilds\n";
}

/**
 * @brief Reproject live hit points while moving the camera and changing nonuniform scale.
 * @param renderer Offscreen target using the existing warm graph pipeline.
 * @param encoded Whether the color attachment expects sRGB bytes.
 * @throws std::runtime_error For a stale coordinate, failed readback or pipeline rebuild.
 */
template <typename Target>
void CheckTransformEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    ShaderGraph graph;
    const auto  hit     = graph.Geometry();
    const auto  local   = graph.VectorTransform(hit.position_, "WORLD", "OBJECT", "POINT");
    const auto  depth   = graph.VectorTransform(hit.position_, "WORLD", "CAMERA", "POINT");
    const auto  normal  = graph.VectorTransform({1, 1, 0}, "OBJECT", "WORLD", "NORMAL");
    const auto  output  = graph.EmissionNode(graph.Rgb(
        graph.Math("MULTIPLY_ADD", graph.SplitXyz(local)[0], 0.125f, 0.5f),
        graph.Multiply(graph.SplitXyz(depth)[2], 0.125f),
        graph.SplitXyz(normal)[0]));
    const auto  first   = graph.Compile(output);
    const auto  mesh    = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(8, 4), first);
    const auto  initial = renderer.RenderToImage(scene, camera);
    const auto  warm    = renderer.ForwardPipelineBuildCount();

    /*
     * Changing only the destination of a normal keeps the scalar operation
     * layout intact. The camera and placement must still vary independently.
     */
    for (unsigned step = 0; step < 12; ++step) {
        const float sx  = 0.625f + 0.125f * float(step);
        const float dx  = 0.125f * float(step % 3);
        const float z   = 0.25f * float(step % 4);
        const float eye = 3.f + 0.25f * float(step);
        mesh->position_.Set(dx, 0, z);
        mesh->scale_.Set(sx, 1, 1);
        camera.position_.Set(0, 0, eye);
        graph.SetProperty(normal.first, "convertTo", std::string{step % 2 ? "WORLD" : "CAMERA"});
        mesh->SetMaterial(graph.Compile(output));
        const auto frame = renderer.RenderToImage(scene, camera);
        Check(frame.pixels_.size() == 48 * 32 * 4, "Invalid transform frame extent");
        for (unsigned pixel = 0; pixel < 48 * 32; ++pixel) {
            const float     x = (float(pixel % 48) - 23.5f) / 16.f;
            const glm::vec3 expected{
                (x - dx) / sx * 0.125f + 0.5f, (eye - z) * 0.125f, sx / std::sqrt(sx * sx + 1.f)};
            for (unsigned channel = 0; channel < 3; ++channel) {
                const float value = encoded
                                        ? 1.055f * std::pow(expected[channel], 1.f / 2.4f) - 0.055f
                                        : expected[channel];
                const int   code  = int(std::lround(255.f * value));
                if (std::abs(int(frame.pixels_[4 * pixel + channel]) - code) > 1) {
                    throw std::runtime_error(
                        "Vector Transform edit " + std::to_string(step) + " pixel " +
                        std::to_string(pixel) + " channel " + std::to_string(channel) +
                        " expected " + std::to_string(code) + " got " +
                        std::to_string(frame.pixels_[4 * pixel + channel]));
                }
            }
        }
    }
    mesh->position_.Set(0, 0, 0);
    mesh->scale_.Set(1, 1, 1);
    camera.position_.Set(0, 0, 3);
    mesh->SetMaterial(first);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == initial.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Transform edits changed an old snapshot or replaced the pipeline");
    std::cout << "Vector Transform live graph, 12 edits, 0 rebuilds\n";
}

/**
 * @brief Exercise independent instance uniforms, camera overrides and detached trace captures.
 * @throws std::runtime_error For shared values, stale edits or changes in shader layout.
 */
void CheckObjectCapture() {
    ShaderGraph graph;
    const auto  info     = graph.ObjectInfo();
    const auto  x        = graph.SplitXyz(info.location_)[0];
    auto        material = graph.Emission(graph.Rgb(x, info.random_, info.alpha_));
    using Detail::ObjectBit;
    using Detail::ObjectField;
    using Detail::ViewResponse;
    Check(
        Detail::ObjectDemand(material, false) ==
            (ObjectBit(ObjectField::X) | ObjectBit(ObjectField::RANDOM) |
             ObjectBit(ObjectField::ALPHA)),
        "Unused object fields survived liveness analysis");
    const auto  original = material.Standard()->view_response_;
    const auto& code     = original->programs_[ViewResponse::EMISSION];
    Check(
        code && code->Rows().size() == 1 && code->ReturnsColor(),
        "Object operands occupied extra instruction rows");

    /*
     * Exercise the large placement threshold, where ordinary opaque draws
     * would be copied in batches without visiting the individual slots.
     */
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 4);
    const auto mesh =
        scene.CreateChild<InstancedMesh>(std::make_shared<PlaneGeometry>(1, 1), material, 256);
    mesh->name_            = "Instances";
    mesh->object_color_.a_ = 0.25f;
    mesh->position_.Set(2, 0, 0);
    for (unsigned i = 0; i < 256; ++i) {
        auto matrix = mesh->GetMatrixAt(i);
        matrix[12]  = float(i);
        mesh->SetMatrixAt(i, matrix);
    }
    const TraceOptions options{
        .size_ = {16, 16},
          .samples_per_pixel_ = 1, .max_bounces_ = 0
    };
    const auto first       = Detail::CaptureTraceScene(scene, camera, options);
    mesh->object_color_.a_ = 0.75f;
    mesh->position_.Set(3, 0, 0);
    mesh->SetMaterial(MeshBasicMaterial{});
    scene.override_material_ = std::make_shared<MeshMaterial>(material);
    const auto second        = Detail::CaptureTraceScene(scene, camera, options);
    Check(
        first.draws_.size() == 256 && second.draws_.size() == 256,
        "Missing object placement in a trace snapshot");
    const auto read = [&](const Detail::Draw& draw) {
        const auto& response = draw.Material().Standard()->view_response_;
        Check(
            Detail::ProgramKey{0, original} == Detail::ProgramKey{0, response},
            "Object data affected the pipeline layout");
        return response->Evaluate(ViewResponse::EMISSION, {0, 0, 1}, {0, 0, 1}, true, 1.f);
    };
    const float random = read(first.draws_.front()).y;
    for (unsigned i = 0; i < 256; ++i) {
        const auto a = read(first.draws_[i]);
        const auto b = read(second.draws_[i]);
        Check(
            a.x == float(i + 2) && b.x == float(i + 3) && a.z == 0.25f && b.z == 0.75f,
            "Object inputs leaked between instances or captures");
        Check(
            a.y == b.y && a.y >= 0 && a.y <= 1 && (!i || a.y != random),
            "Instance variation changed with transform or material override");
    }
}

/**
 * @brief Change shared object parameters and graph pools between synchronous draws.
 * @param renderer Warm 48 by 32 target.
 * @param encoded Whether output RGB uses the sRGB transfer function.
 * @throws std::runtime_error When an edit is stale or creates another pipeline.
 */
template <typename Target>
void CheckObjectEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    const auto compile = [] {
        ShaderGraph graph;
        const auto  info = graph.ObjectInfo();
        const auto  x    = graph.SplitXyz(info.location_)[0];
        const auto  r    = graph.SplitRgb(info.color_)[0];
        return graph.Emission(graph.Rgb(
            graph.Math("MULTIPLY_ADD", x, 0.5f, 0.5f),
            graph.Multiply(r, info.alpha_),
            graph.Multiply(info.object_index_, 0.0625f)));
    };
    const auto original = compile();
    const auto mesh =
        scene.CreateChild<InstancedMesh>(std::make_shared<PlaneGeometry>(1.5f, 2.f), original, 2);
    const auto place = [&](unsigned slot, float x) {
        auto matrix = mesh->GetMatrixAt(slot);
        matrix[12]  = x;
        mesh->SetMatrixAt(slot, matrix);
    };
    place(0, -0.75f);
    place(1, 0.75f);
    const auto initial = renderer.RenderToImage(scene, camera);
    const auto warm    = renderer.ForwardPipelineBuildCount();
    for (unsigned step = 0; step < 12; ++step) {
        const auto t        = float(step + 1) / 16.f;
        mesh->object_color_ = {t, 0.25f, 0.5f, 0.75f};
        mesh->pass_index_   = 14 - step;
        place(step % 2, 0.75f);
        place(1 - step % 2, -0.75f);
        if (step % 3 == 2) {
            mesh->SetMaterial(compile());
        }
        const auto frame = renderer.RenderToImage(scene, camera);
        Check(frame.pixels_.size() == 48 * 32 * 4, "Invalid object frame extent");
        for (int pixel = 0; pixel < 48 * 32; ++pixel) {
            const glm::vec3 expected{
                pixel % 48 < 24 ? 0.125f : 0.875f, t * 0.75f, float(14 - step) / 16.f};
            for (int c = 0; c < 3; ++c) {
                const float value =
                    encoded ? 1.055f * std::pow(expected[c], 1.f / 2.4f) - 0.055f : expected[c];
                Check(
                    std::abs(int(frame.pixels_[pixel * 4 + c]) - int(std::lround(value * 255))) <=
                        1,
                    "Object edits or instance transforms were stale");
            }
        }
    }
    mesh->object_color_ = {1, 1, 1, 1};
    mesh->pass_index_   = 0;
    mesh->SetMaterial(original);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == initial.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Object edits changed a snapshot or rebuilt a warm pipeline");
    std::cout << "Object Info live graph, 12 edits, 4 pool swaps, 0 rebuilds\n";
}

/**
 * @brief Verify live graph and attribute edits independently at every sample location.
 * @param renderer Offscreen raster target.
 * @param encoded Whether its color attachment contains sRGB values.
 * @throws std::runtime_error If data was applied twice, a snapshot changed or a PSO was rebuilt.
 */
template <typename Target>
void CheckVertexColorEdits(Target& renderer, bool encoded) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    const auto  plane = std::make_shared<PlaneGeometry>(6, 6);
    ShaderGraph graph;
    const auto  mesh  = scene.CreateChild<Mesh>(plane, graph.Emission({0.25f, 0.5f, 0.75f}));
    const auto  plain = renderer.RenderToImage(scene, camera);
    /*
     * Neither the attribute nor its source node existed in the first frame.
     * Cover RGB gradients and fully transparent but colored corners.
     */
    std::array<Color, 4> colors;
    for (unsigned i = 0; i < colors.size(); ++i) {
        const auto uv = plane->Vertices()[i].uv_;
        colors[i]     = {uv.x_, uv.y_, 0.75f, 1.f - uv.y_};
    }
    plane->SetColors(colors, "Paint");
    const auto firstMesh     = Geometry::Snapshot(plane);
    const auto source        = graph.VertexColor("Paint");
    const auto root          = graph.EmissionNode(source.color_);
    const auto firstMaterial = graph.Compile(root);
    mesh->SetMaterial(firstMaterial);
    const auto firstFrame = renderer.RenderToImage(scene, camera);
    const auto warm       = renderer.ForwardPipelineBuildCount();
    const auto encode     = [&](float c) {
        if (encoded) {
            c = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
        }
        return int(std::lround(c * 255.f));
    };
    for (unsigned pass = 0; pass < 2; ++pass) {
        if (pass) {
            for (auto& c : colors) {
                std::swap(c.r_, c.g_);
                c.b_ = 0.25f;
                c.a_ = 1.f - c.a_;
            }
            plane->SetColors(colors, "Mask");
        }
        const std::array<std::string, 3> names{
            "", pass ? "Mask" : "Paint", pass ? "Paint" : "Mask"};
        for (unsigned step = 0; step < 6; ++step) {
            const auto alpha   = bool(step % 2);
            const auto missing = step >= 4;
            const auto gain    = pass ? 0.75f : 0.875f;
            graph.SetProperty(source.color_.first, "layerName", names[step / 2]);
            graph.Connect(alpha ? source.alpha_ : source.color_, root, "color");
            graph.Set(root, "strength", gain);
            mesh->SetMaterial(graph.Compile(root));
            const auto frame = renderer.RenderToImage(scene, camera);
            Check(frame.pixels_.size() == 48 * 32 * 4, "Unexpected vertex color extent");
            for (int i = 0; i < 48 * 32; ++i) {
                const float u        = 0.5f + (float(i % 48) - 23.5f) / 96.f;
                const float v        = 0.5f + (float(i / 48) - 15.5f) / 96.f;
                const auto  rgb      = pass ? glm::vec3{v, u, 0.25f} : glm::vec3{u, v, 0.75f};
                const auto  selected = alpha ? glm::vec3{pass ? v : 1.f - v} : rgb;
                const auto  expected = missing ? glm::vec3{float(alpha)} : selected;
                for (int channel = 0; channel < 3; ++channel) {
                    const int  value = frame.pixels_[4 * i + channel];
                    const auto code  = encode(gain * expected[channel]);
                    if (std::abs(value - code) > 1) {
                        throw std::runtime_error(
                            "Vertex color edit " + std::to_string(6 * pass + step) + " pixel " +
                            std::to_string(i) + " expected " + std::to_string(code) + " got " +
                            std::to_string(value));
                    }
                }
                Check(frame.pixels_[4 * i + 3] == 255, "Vertex color alpha leaked into coverage");
            }
        }
    }
    mesh->SetGeometry(firstMesh);
    mesh->SetMaterial(firstMaterial);
    Check(
        renderer.RenderToImage(scene, camera).pixels_ == firstFrame.pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Color replay replaced a warm pipeline or mesh");
    /*
     * Isolate duplicate multiplication by comparing an explicit color
     * layer against the same diffuse albedo on an uncolored mesh.
     */
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    sun->position_.Set(0, 0, 1);
    const Color albedo{0.25f, 0.5f, 0.75f, 1};
    colors.fill(albedo);
    plane->SetColors(colors);
    mesh->SetGeometry(plane);
    mesh->SetMaterial(graph.Diffuse(graph.VertexColor().color_));
    const auto lit = renderer.RenderToImage(scene, camera);
    mesh->SetGeometry(std::make_shared<PlaneGeometry>(6, 6));
    mesh->SetMaterial(graph.Diffuse(albedo));
    const auto constant = renderer.RenderToImage(scene, camera);
    Check(
        lit.pixels_.size() == plain.pixels_.size() && lit.pixels_[2] > 0 &&
            constant.pixels_.size() == lit.pixels_.size(),
        "Unlit vertex color control");
    for (std::size_t i = 0; i < lit.pixels_.size(); ++i) {
        Check(
            std::abs(int(lit.pixels_[i]) - int(constant.pixels_[i])) <= 1,
            "Color attribute changed diffuse albedo twice");
    }
    std::cout << "Vertex color live graph, 12 edits, 0 rebuilds\n";
}

/**
 * @brief Alternate independent snapshots, node pools and graph topologies across frames.
 * @param renderer Small offscreen target, optionally prewarmed with the WebGPU interpreter.
 * @param limit Maximum number of new PSOs permitted over the entire edit sequence.
 * @throws std::runtime_error If colors, graph sharing or pipeline residency are incorrect.
 */
template <typename Target>
void CheckGraphChanges(Target& renderer, unsigned limit) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.Set(0, 0, 3);
    const auto geometry = std::make_shared<PlaneGeometry>(4, 3);
    const auto material = [](unsigned depth, float scale, unsigned unused) {
        ShaderGraph graph;
        /*
         * Unreachable nodes change pool IDs. Only the live register layout may
         * participate in the cache key. The pool dies before the next draw.
         */
        for (unsigned i = 0; i < unused; ++i) {
            static_cast<void>(graph.DiffuseNode({0, 1, 0}));
        }
        auto value = graph.Sum(graph.Facing(), graph.Fresnel(2.f));
        for (unsigned i = 0; i < depth; ++i) {
            value = graph.Sum(value, 0.025f);
        }
        return graph.Emission({1, 0.5f, 0.25f}, graph.Multiply(value, scale));
    };
    const auto start    = renderer.ForwardPipelineBuildCount();
    const auto original = material(0, 1, 0);
    const auto mesh     = scene.CreateChild<Mesh>(geometry, original);
    const auto draw     = [&](const MeshMaterial& next) {
        mesh->SetMaterial(next);
        return renderer.RenderToImage(scene, camera);
    };
    const auto first   = draw(original);
    const auto warm    = renderer.ForwardPipelineBuildCount();
    const auto changed = draw(material(0, 0.25f, 7));
    Check(
        first.pixels_.front() > changed.pixels_.front() &&
            first.pixels_ == draw(material(0, 1, 2)).pixels_ &&
            renderer.ForwardPipelineBuildCount() == warm,
        "Isomorphic graphs compiled a PSO or reused stale operands");
    /*
     * Exercise new layouts one at a time. A draw-count heuristic alone cannot
     * bound the number of native compilations across these replacements.
     */
    std::array<unsigned char, 16> red{};
    for (unsigned pass = 0; pass < 4; ++pass) {
        for (unsigned i = 0; i < red.size(); ++i) {
            const auto frame = draw(material(i, 1, pass));
            const auto value = frame.pixels_.front();
            Check(!i || value > red[i - 1], "Changed topology failed to update emission");
            Check(!pass || red[i] == value, "Replay changed a graph's pixels");
            red[i] = value;
        }
    }
    const auto count = renderer.ForwardPipelineBuildCount() - start;
    Check(
        count <= limit && first.pixels_ == draw(original).pixels_ &&
            renderer.ForwardPipelineBuildCount() == start + count,
        "Runtime graph replacements caused repeated PSO builds");
    std::cout << "Runtime graphs 16 layouts, 64 swaps, " << count
              << " new PSOs, identical-layout edits and restore 0 rebuilds\n";
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
    sun->position_.Set(0.5f, 0.35f, 1.f);
    CheckMetallicEdits(
        [&](const MeshMaterial& value) {
            const auto frame = draw(value);
            return glm::vec3{frame.pixels_[0], frame.pixels_[1], frame.pixels_[2]};
        },
        [&] { return renderer.ForwardPipelineBuildCount(); },
        true);
    std::cout << "Metallic anisotropy and rotation, 8 edits, 0 rebuilds\n";
    std::cout << "Metallic live graph, dormant input edits and 8 replays, 0 rebuilds\n";
    CheckGroupEdits(
        [&](const MeshMaterial& value) {
            const auto frame = draw(value);
            return glm::vec3{frame.pixels_[0], frame.pixels_[1], frame.pixels_[2]};
        },
        [&] { return renderer.ForwardPipelineBuildCount(); });
    std::cout << "Nested group graph, 8 replacements, 0 rebuilds\n";
    /*
     * Build the interface only after drawing the other layouts. A pool, node
     * id or distribution choice must never become part of a pipeline key.
     */
    sun->position_.Set(0.22f, 0.05f, -1.f);
    ShaderGraph graph;
    const auto  boundary = graph.RefractionNode({0.15f, 0.04f, 0.08f}, 0.72f, 1.45f);
    const auto  snapshot = graph.Compile(boundary);
    const auto  initial  = draw(snapshot);
    const auto  resident = renderer.ForwardPipelineBuildCount();
    unsigned    previous{};
    for (unsigned edit = 0; edit < 8; ++edit) {
        const Color tint{0.1f + edit * 0.04f, 0.04f, 0.08f};
        graph.Set(boundary, "color", tint);
        graph.Set(boundary, "ior", 1.45f + 0.01f * edit);
        graph.SetProperty(boundary, "distribution", edit % 2 ? "GGX" : "BECKMANN");
        const auto  current = draw(graph.Compile());
        ShaderGraph replacement;
        const auto  other = draw(replacement.Refraction(tint, 0.72f, 1.45f + 0.01f * edit));
        Check(
            current.pixels_.front() > previous && current.pixels_ == other.pixels_,
            "Refraction edit or replacement reused stale material data");
        Check(
            draw(snapshot).pixels_ == initial.pixels_ &&
                renderer.ForwardPipelineBuildCount() == resident,
            "Refraction edit invalidated a snapshot or rebuilt a pipeline");
        previous = current.pixels_.front();
    }
    std::cout << "Refraction live graph, 8 edits and 8 pool swaps, 0 rebuilds\n";

    /*
     * Change only IOR on the same instruction graph. Compare every pixel
     * to a second pool using a literal index and retain the first snapshot.
     * Warm the new layout once before counting edits and topology swaps.
     */
    const Color liveTint{0.38f, 0.04f, 0.08f};
    graph.Set(boundary, "color", liveTint);
    const auto index = graph.Multiply(graph.LightPath(), 1.25f);
    graph.Connect(index, boundary, "ior");
    const auto firstLive = graph.Compile(boundary);
    const auto baseline  = draw(firstLive);
    const auto compiled  = renderer.ForwardPipelineBuildCount();
    bool       different = false;
    for (unsigned edit = 0; edit < 8; ++edit) {
        const float ior = 1.25f + edit * 0.125f;
        graph.Set(index, "b", ior);
        const auto  current = draw(graph.Compile());
        ShaderGraph control;
        const auto  fixed = draw(control.Refraction(liveTint, 0.72f, ior));
        Check(current.pixels_ == fixed.pixels_, "The live IOR differs from its constant control");
        different |= current.pixels_ != baseline.pixels_;
    }
    Check(different, "Program IOR edits left all pixels unchanged");
    Check(draw(firstLive).pixels_ == baseline.pixels_, "Program IOR snapshot changed");
    Check(renderer.ForwardPipelineBuildCount() == compiled, "Program IOR edits built a pipeline");
    std::cout << "Refraction IOR, 8 program edits, 0 rebuilds\n";
    CheckCameraEdits(renderer, limit == 0);
    CheckGeometryEdits(renderer, limit == 0);
    CheckAttributeEdits(renderer, limit == 0);
    CheckVertexColorEdits(renderer, limit == 0);
    CheckObjectEdits(renderer, limit == 0);
    CheckTransformEdits(renderer, limit == 0);
    CheckDisplacementEdits(renderer, limit == 0);
    CheckVectorOffsetEdits(renderer, limit == 0);
    CheckNamedAttributeEdits(renderer, limit == 0);
    CheckTangentEdits(renderer, limit == 0);
}

/**
 * @brief Exercise warmup, uniform edits and actual eviction using graph-authored surfaces.
 * @param backend Graphics device to check.
 * @param angle Optional directory containing ANGLE.
 * @throws std::runtime_error When a resident pipeline is rebuilt or a variant is stale.
 */
void CheckWarmup(Backend backend, const std::filesystem::path& angle) {
    RealtimeRenderer renderer{
        48,
        32,
        {.backend_                         = backend,
          .angle_library_directory_         = angle,
          .forward_pipeline_cache_capacity_ = 2}
    };
    Scene scene;
    auto  light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    light->position_.Set(1, 2, 4);
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 20};
    camera.position_.z_ = 4;
    ShaderGraph graph;
    const auto  surface = graph.Add(NodeKind::PRINCIPLED);
    graph.SetSurface(surface);
    const auto mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(1, 1), graph.Compile());
    renderer.Compile(scene, camera);
    const auto warm  = renderer.ForwardPipelineBuildCount();
    const auto first = renderer.RenderToImage(scene, camera);
    graph.Set(surface, "baseColor", Color{0.04f, 0.5f, 0.1f});
    graph.Set(surface, "roughness", 0.25f);
    mesh->SetMaterial(graph.Compile());
    const auto green = renderer.RenderToImage(scene, camera);
    Check(
        warm > 0 && first.pixels_ != green.pixels_ && renderer.ForwardPipelineBuildCount() == warm,
        "Uniform edit failed to reuse a prewarmed pipeline");

    /*
     * Use the base variant between two distinct feature sets. The least recently
     * used variant is then coat, even though the base was created first.
     */
    const auto capture = [&](float coat, float sheen) {
        graph.Set(surface, "coat", coat);
        graph.Set(surface, "sheen", sheen);
        mesh->SetMaterial(graph.Compile());
        return renderer.RenderToImage(scene, camera);
    };
    const auto coat = capture(0.8f, 0);
    static_cast<void>(capture(0, 0));
    if (backend == Backend::VULKAN) {
        /*
         * Vulkan shares the extended PBR variant across coat and sheen. Check that
         * reuse first, then draw a different lighting model for the third pipeline.
         */
        static_cast<void>(capture(0, 0.6f));
        Check(renderer.ForwardPipelineBuildCount() == warm + 1, "Redundant extended PBR variant");
        static_cast<void>(capture(0, 0));
        mesh->SetMaterial(MeshPhongMaterial{});
        static_cast<void>(renderer.RenderToImage(scene, camera));
    } else {
        static_cast<void>(capture(0, 0.6f));
    }
    const auto builds = renderer.ForwardPipelineBuildCount();
    std::cout << "Forward cache warm " << warm << " built " << builds << " resident "
              << renderer.ForwardPipelineCacheSize() << '\n';
    Check(
        builds == warm + 2 && renderer.ForwardPipelineCacheSize() == 2,
        "Distinct shader features did not respect the pipeline budget");
    Check(
        capture(0, 0).pixels_ == green.pixels_ && renderer.ForwardPipelineBuildCount() == builds,
        "The recently used variant was evicted");
    Check(
        capture(0.8f, 0).pixels_ == coat.pixels_ &&
            renderer.ForwardPipelineBuildCount() == builds + 1,
        "The evicted coat pipeline was not reconstructed correctly");
    renderer.TrimForwardPipelineCache(1);
    Check(
        renderer.ForwardPipelineCacheSize() == 1 && capture(0.8f, 0).pixels_ == coat.pixels_ &&
            renderer.ForwardPipelineBuildCount() == builds + 1,
        "Partial trim dropped the most recently used PSO");
    renderer.TrimForwardPipelineCache();
    Check(
        !renderer.ForwardPipelineCacheSize() && capture(0, 0).pixels_ == green.pixels_ &&
            renderer.ForwardPipelineBuildCount() == builds + 2,
        "Explicit cache release retained a stale PSO or changed rendering");
    renderer.TrimForwardPipelineCache();
    CheckGraphChanges(renderer, backend == Backend::METAL ? 2u : 1u);
    Check(renderer.ForwardPipelineCacheSize() <= 2, "Graph edits exceeded the PSO budget");
    renderer.TrimForwardPipelineCache();
    Check(!renderer.ForwardPipelineCacheSize(), "Live graph entries survived a complete trim");
}

/**
 * @brief Probe the forward closures and edit the scattering order in place.
 * @param renderer Initialized raster device with a 48 by 32 framebuffer.
 * @throws std::runtime_error For a missing lobe, backdrop leakage or pipeline rebuild.
 */
void CheckForwardGgx(RealtimeRenderer& renderer) {
    /*
     * Capture the pipeline counter after warming all four bands. Allow one
     * code point for GPU rounding here. The external audit remains exact.
     */
    std::size_t warmed = 0;
    ProbeForwardGgx(
        [&](const Scene& scene, const Camera& camera, const auto& expected, bool multi) {
            const auto frame = renderer.RenderToImage(scene, camera);
            if (multi) {
                warmed = renderer.ForwardPipelineBuildCount();
            }
            Check(
                renderer.ForwardPipelineBuildCount() == warmed, "Changing GGX rebuilt a pipeline");

            /*
             * Each band covers twelve columns of the 48 by 32 target. Sample
             * its center so MSAA cannot mix the material with either neighbor.
             */
            for (std::size_t i = 0; i < expected.size(); ++i) {
                const auto center  = 4 * (48 * 16 + 6 + 12 * (i / 3));
                const int  channel = frame.pixels_.at(center + i % 3);
                Check(
                    std::abs(channel - expected[i]) <= 1,
                    "Forward closure differs at band " + std::to_string(i / 3) + " channel " +
                        std::to_string(i % 3) + " value " + std::to_string(channel));
            }
            std::cout << "Forward GGX " << (multi ? "multi" : "single") << " red "
                      << int(frame.pixels_.at(4 * (48 * 16 + 18))) << " pipeline count " << warmed
                      << '\n';
        });
}

/**
 * @brief Render the node graph to a native framebuffer with an explicit device.
 * @param backend Selected graphics API.
 * @param angle Optional ANGLE directory for desktop GLES.
 * @throws std::runtime_error If presentation uses the wrong backend, projection or color.
 */
void CheckRaster(Backend backend, const std::filesystem::path& angle) {
    RealtimeRenderer renderer{
        32, 32, {.backend_ = backend, .angle_library_directory_ = angle}
    };
    renderer.SetSize(48, 32);
    Scene scene;
    scene.background_ = Color{0, 0, 0.25f, 1};
    ShaderGraph graph;
    const auto  node = graph.Add(NodeKind::EMISSION);
    graph.Set(node, "color", Color{0.6f, 0, 0});
    graph.SetSurface(node);
    const auto mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(1, 1), graph.Compile());
    mesh->position_.Set(0, 0, -3);
    PhysicalCamera camera;
    const auto     image   = renderer.RenderToImage(scene, camera);
    constexpr auto kCenter = 4 * (16 * 48 + 24);
    Check(
        renderer.GetBackend() == backend && image.size_ == PixelSize{48, 32} &&
            image.pixels_[kCenter] > 100 && image.pixels_[kCenter + 1] < 4 && image.pixels_[2] > 40,
        "Raster projection, graph or clear color failed");

    /*
     * Test the thin lens using a straight edge at the center of a 48-pixel image.
     * At focus, sample jitter moves the edge by less than one pixel. Off focus
     * the image footprint must extend at least two pixels into the dark region.
     */
    scene.SetSsaa({.samples_ = 16, .unbiased_ = false});
    mesh->position_.Set(0.5f, 0, -1);
    camera.SetAperture(1);
    camera.SetFocusDistance(1);
    const auto focused = renderer.RenderToImage(scene, camera);
    camera.SetFocusDistance(0.25f);
    const auto defocused = renderer.RenderToImage(scene, camera);
    Check(
        focused.pixels_[kCenter - 8] < 4 && defocused.pixels_[kCenter - 8] > 8,
        "Raster aperture did not change edge coverage");
    mesh->SetMaterial(Procedural());
    mesh->position_.Set(0, 0, -1.35f);
    camera.SetFocusDistance(1.35f);
    scene.SetSsaa({.samples_ = 1});
    const auto gradient = renderer.RenderToImage(scene, camera);
    Check(
        gradient.pixels_[kCenter - 40] > gradient.pixels_[kCenter - 38] + 40 &&
            gradient.pixels_[kCenter + 42] > gradient.pixels_[kCenter + 40] + 40,
        "Raster material dropped its procedural emission map");

    /*
     * Both controls and view direction must change rendered pixels while reusing
     * the exact same PBR pipeline as the preceding procedural emission material.
     */
    const auto builds = renderer.ForwardPipelineBuildCount();

    /*
     * Changing radial topology invalidates the map, while the material
     * layout and the resident forward pipeline remain identical.
     */
    ShaderGraph pattern;
    pattern.SetBakeSize({64, 64});
    const auto sector = pattern.RadialTiling(6.5f, 0.45f, true);
    const auto cells  = pattern.Voronoi(4.f, 1.f, sector);
    pattern.Set(cells, "dimensions", "2D");
    mesh->SetMaterial(pattern.Emission(pattern.Output(cells, "color")));
    const auto tiled = renderer.RenderToImage(scene, camera);
    pattern.Set(sector, "sides", 3.f);
    mesh->SetMaterial(pattern.Compile());
    const auto edited = renderer.RenderToImage(scene, camera);
    Check(
        tiled.pixels_ != edited.pixels_ && renderer.ForwardPipelineBuildCount() == builds,
        "Radial parameter edit left stale pixels or rebuilt the pipeline");

    /*
     * The exposure is applied after resolving a floating-point texture.
     * Clipping terrain to [0,1] before scaling would cap red at 64.
     */
    ShaderGraph moving;
    moving.SetBakeSize({31, 27});
    const auto terrain = moving.Noise4D(0.23f, 3.f, 0.f);
    moving.Set(terrain, "fractal", "HETERO_TERRAIN");
    moving.Set(terrain, "offset", 2.f);
    const auto frozen = moving.Emission(terrain, 0.25f);
    mesh->SetMaterial(frozen);
    const auto early = renderer.RenderToImage(scene, camera);
    moving.Set(terrain, "w", 0.79f);
    mesh->SetMaterial(moving.Compile());
    const auto late = renderer.RenderToImage(scene, camera);
    mesh->SetMaterial(frozen);
    const auto restored = renderer.RenderToImage(scene, camera);
    Check(
        early.pixels_[kCenter] > 64 && late.pixels_[kCenter] > 64 &&
            early.pixels_ != late.pixels_ && early.pixels_ == restored.pixels_ &&
            renderer.ForwardPipelineBuildCount() == builds,
        "4D texture update lost HDR, pixels or pipeline reuse");

    ShaderGraph spectral;
    spectral.SetBakeSize({17, 13});
    const auto thermal = spectral.Blackbody(spectral.Remap(spectral.Gabor(), 1100.f, 1500.f));
    auto       emitter = spectral.Emission(thermal, 0.16f);
    emitter.MarkNeedsUpdate();
    mesh->SetMaterial(emitter);
    const auto warm = renderer.RenderToImage(scene, camera);
    Check(
        warm.pixels_[kCenter] > 115 && warm.pixels_[kCenter + 2] < 10 &&
            renderer.ForwardPipelineBuildCount() == builds,
        "Raster spectral map clipped or rebuilt the pipeline");

    /*
     * The direct and filtered 640 nm red channels differ by several byte codes.
     * A camera override and an ordinary mesh draw must use the same table.
     */
    const auto red           = spectral.Emission(spectral.Wavelength(640.f));
    scene.override_material_ = std::make_shared<MeshMaterial>(red);
    const auto replacement   = renderer.RenderToImage(scene, camera);
    scene.override_material_.reset();
    mesh->SetMaterial(red);
    const auto assigned = renderer.RenderToImage(scene, camera);
    Check(
        assigned.pixels_[kCenter] > 100 &&
            replacement.pixels_[kCenter] == assigned.pixels_[kCenter],
        "Scene override selected a different wavelength conversion");

    /*
     * Replacing a spectral map with view-dependent color must reuse the pipeline.
     */
    const auto edge = graph.Facing();
    mesh->SetMaterial(graph.Emission(graph.Mix({1, 0, 0}, {0, 0, 1}, edge)));
    mesh->position_.Set(0, 0, 0);
    OrthographicCamera probe{-1.5f, 1.5f, 1, -1, 0.1f, 20};
    probe.position_.Set(0, 0, 2);
    probe.LookAt(0, 0, 0);
    const auto front = renderer.RenderToImage(scene, probe);
    probe.position_.Set(std::sqrt(3.f), 0, 1);
    probe.LookAt(0, 0, 0);
    const auto angleFrame = renderer.RenderToImage(scene, probe);
    graph.Set(edge, "blend", 0.8f);
    mesh->SetMaterial(graph.Compile());
    const auto changed = renderer.RenderToImage(scene, probe);
    Check(
        front.pixels_[kCenter] > 240 && front.pixels_[kCenter + 2] < 6 &&
            angleFrame.pixels_[kCenter + 2] > 95 && angleFrame.pixels_[kCenter] > 95 &&
            changed.pixels_[kCenter + 2] > angleFrame.pixels_[kCenter + 2] + 20,
        "Raster angular tint did not track camera and material changes");
    Check(
        renderer.ForwardPipelineBuildCount() == builds, "Angular inputs rebuilt the PBR pipeline");
    std::cout << "Angular edits built " << renderer.ForwardPipelineBuildCount() - builds
              << " pipelines\n";
    probe.position_.Set(0, 0, 2);
    probe.LookAt(0, 0, 0);

    /*
     * Compare the entire forward image against a constant for the same camera.
     * The path program changes topology, parameters and the published snapshot.
     * None of those edits may affect the raster pipeline or its material layout.
     */
    ShaderGraph law;
    const auto  power      = law.LightFalloff(0.25f, 4.f);
    const auto  value      = law.Math("ADD", power, law.Output(power, "constant"));
    const auto  expression = law.Emission({1, 0.25f, 0.5f}, value);
    Check(
        expression.Standard()->view_response_ && expression.ForwardGraph() &&
            !expression.ForwardGraph()->Standard()->view_response_,
        "A path program leaked into the forward material");
    mesh->SetMaterial(expression);
    const auto scripted = renderer.RenderToImage(scene, probe);
    law.Set(power, "smooth", 16.f);
    mesh->SetMaterial(law.Compile());
    const auto smoothed = renderer.RenderToImage(scene, probe);
    mesh->SetMaterial(law.Emission({1, 0.25f, 0.5f}, 0.5f));
    const auto plain = renderer.RenderToImage(scene, probe);
    Check(
        scripted.pixels_ == plain.pixels_ && smoothed.pixels_ == plain.pixels_ &&
            plain.pixels_[kCenter] > 100 && renderer.ForwardPipelineBuildCount() == builds,
        "Path program changed the forward frame or pipeline count");
    std::cout << "Verified forward program isolation with zero additional pipelines\n";

    if (backend == Backend::GLES) {
        /*
         * Each channel has a separate region in the same page. The third
         * crosses row 1024. Verify the final literal on both sides of an
         * edit, then reuse the original page after a smaller material.
         */
        ShaderGraph large;
        auto        chain = large.Fresnel(2.f);
        for (unsigned i = 0; i < 352; ++i) {
            chain = large.Sum(chain, 1.f / 1024.f);
        }
        const auto control = large.Math("MULTIPLY_ADD", chain, 0.5f, 0.0625f);
        const auto root    = large.Add(
            NodeKind::PRINCIPLED,
            {
                {       "roughness",        control},
                {       "metalness",        control},
                {"emissionStrength",        control},
                {   "emissionColor", Color{1, 0, 0}}
        });
        const auto  page     = large.Compile(root);
        const auto& response = page.ForwardGraph() ? page.ForwardGraph()->Standard()->view_response_
                                                   : page.Standard()->view_response_;
        Check(response && response->TraceRows() > 1024, "Expected a multi-line GLES program");
        mesh->SetMaterial(page);
        const auto first = renderer.RenderToImage(scene, probe);
        large.Set(control, "c", 0.3125f);
        mesh->SetMaterial(large.Compile(root));
        const auto  next = renderer.RenderToImage(scene, probe);
        const float gain = (1.f / 9.f + 352.f / 1024.f) * 0.5f + 0.0625f;
        Check(
            std::abs(int(first.pixels_[kCenter]) - 255.f * gain) <= 2 &&
                std::abs(int(next.pixels_[kCenter]) - 255.f * (gain + 0.25f)) <= 2,
            "GLES lost a literal while reading a multi-line program");
        mesh->SetMaterial(expression);
        Check(
            renderer.RenderToImage(scene, probe).pixels_ == scripted.pixels_,
            "GLES reused a program page for an ordinary material");
        mesh->SetMaterial(page);
        Check(
            renderer.RenderToImage(scene, probe).pixels_ == first.pixels_ &&
                renderer.ForwardPipelineBuildCount() == builds,
            "GLES changed a frozen program page or rebuilt its pipeline");
        std::cout << "Verified GLES multi-line program edits and pipeline reuse\n";
    }
    if (backend == Backend::METAL) {
        ShaderGraph layers;
        const auto  sum      = layers.Sum(layers.Facing(), layers.Fresnel(2.f));
        const auto  square   = layers.Multiply(sum, sum);
        const auto  gain     = layers.Multiply(square, 40.5f);
        const auto  original = layers.Emission({1, 0.25f, 0.5f}, gain);
        mesh->SetMaterial(original);
        const auto generated = renderer.RenderToImage(scene, probe);
        Check(
            std::abs(int(generated.pixels_[kCenter]) - plain.pixels_[kCenter]) <= 1 &&
                renderer.ForwardPipelineBuildCount() == builds + 1,
            "Generated Metal shader disagrees with a constant emitter");
        layers.Set(gain, "b", 20.25f);
        mesh->SetMaterial(layers.Compile());
        const auto dimmed = renderer.RenderToImage(scene, probe);
        mesh->SetMaterial(law.Emission({1, 0.25f, 0.5f}, 0.25f));
        const auto reference = renderer.RenderToImage(scene, probe);
        std::cout << "Metal material " << int(generated.pixels_[kCenter]) << " dimmed "
                  << int(dimmed.pixels_[kCenter]) << " reference "
                  << int(reference.pixels_[kCenter]) << " pipelines "
                  << renderer.ForwardPipelineBuildCount() - builds << '\n';
        Check(
            std::abs(int(dimmed.pixels_[kCenter]) - reference.pixels_[kCenter]) <= 1 &&
                dimmed.pixels_[kCenter] < generated.pixels_[kCenter] &&
                renderer.ForwardPipelineBuildCount() == builds + 1,
            "Uniform edit rebuilt the Metal program or read stale operands");
        mesh->SetMaterial(layers.Emission({1, 0.25f, 0.5f}, layers.Sum(square, 0.75f)));
        const auto added = renderer.RenderToImage(scene, probe);
        Check(
            added.pixels_[kCenter] > generated.pixels_[kCenter] &&
                renderer.ForwardPipelineBuildCount() == builds + 2,
            "Different graph shape reused an incompatible fragment");
        mesh->SetMaterial(original);
        Check(
            renderer.RenderToImage(scene, probe).pixels_ == generated.pixels_ &&
                renderer.ForwardPipelineBuildCount() == builds + 2,
            "Switching back failed to reuse a cached Metal pipeline");
        /*
         * Three 125-row programs exceed the 4 KiB inline limit. Constant inputs
         * still come from independent channel-relative addresses.
         */
        ShaderGraph large;
        auto        chain = large.Fresnel(2.f);
        for (unsigned i = 0; i < 124; ++i) {
            chain = large.Sum(chain, 0.001f);
        }
        const auto largeRoot = large.Add(
            NodeKind::PRINCIPLED,
            {
                {       "roughness",          chain},
                {       "metalness",          chain},
                {"emissionStrength",          chain},
                {   "emissionColor", Color{1, 0, 0}}
        });
        const auto heavy = large.Compile(largeRoot);
        Check(heavy.Standard()->view_response_->TraceRows() == 387, "Unexpected SVM payload size");
        mesh->SetMaterial(heavy);
        const auto largeFrame = renderer.RenderToImage(scene, probe);
        Check(
            std::abs(int(largeFrame.pixels_[kCenter]) - 60) <= 2,
            "Large Metal material buffer lost its program operands");
        /*
         * Uniform edits to the third operand must not create another pipeline.
         * Replacing it with a register must specialize a different expression.
         */
        const auto bias = large.Math("MULTIPLY_ADD", chain, 0.5f, 0.1f);
        mesh->SetMaterial(large.Emission(bias));
        const auto originalBias = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
        const auto compiled     = renderer.ForwardPipelineBuildCount();
        large.Set(bias, "c", 0.3f);
        mesh->SetMaterial(large.Compile());
        const auto updatedBias = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
        Check(
            std::abs(int(updatedBias) - int(originalBias) - 51) <= 1 &&
                renderer.ForwardPipelineBuildCount() == compiled,
            "Third operand defeated PSO reuse");
        mesh->SetMaterial(large.Emission(large.Math("MULTIPLY_ADD", chain, 0.5f, chain)));
        const auto linkedBias = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
        Check(
            std::abs(int(linkedBias) - 90) <= 2 &&
                renderer.ForwardPipelineBuildCount() == compiled + 1,
            "Third input register reused an incompatible shader");
        /*
         * A single layout uses native expressions. Confirm that a terminal
         * RGB row can return different channels without a final scalar mix.
         */
        const auto rgb = large.Rgb(chain, bias, large.Math("SINE", chain));
        mesh->SetMaterial(large.Emission(rgb));
        const auto spectrum = renderer.RenderToImage(scene, probe);
        Check(
            std::abs(int(spectrum.pixels_[kCenter]) - 60) <= 2 &&
                std::abs(int(spectrum.pixels_[kCenter + 1]) - 106) <= 2 &&
                std::abs(int(spectrum.pixels_[kCenter + 2]) - 59) <= 2,
            "Specialized Metal shader lost its RGB terminal");
        /*
         * The selected path socket is a parameter. A change from camera
         * to glossy must update a specialized shader without a PSO rebuild.
         */
        const auto path   = large.LightPath();
        const auto dark   = large.EmissionNode({0, 0, 0});
        const auto lit    = large.EmissionNode({1, 0.25f, 0.5f}, 0.25f);
        const auto choice = large.MixShader(dark, lit, path);
        mesh->SetMaterial(large.Compile(choice));
        const auto primary    = renderer.RenderToImage(scene, probe);
        const auto pathBuilds = renderer.ForwardPipelineBuildCount();
        large.Connect(path.first, "isGlossyRay", choice, "factor");
        mesh->SetMaterial(large.Compile());
        const auto secondary = renderer.RenderToImage(scene, probe);
        Check(
            primary.pixels_[kCenter] == reference.pixels_[kCenter] &&
                secondary.pixels_[kCenter] == 0 &&
                renderer.ForwardPipelineBuildCount() == pathBuilds,
            "Path selector changed pipeline layout");
        std::cout << "Verified Metal graph specialization and uniform-only edits\n";
    }

    /*
     * A sloped plane facing away from the key light must brighten when inverted.
     * Doubling the mesh width halves the gradient. At zero strength the result
     * must lie between the two orientations, without creating another PSO.
     */
    const auto key = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2);
    key->position_.Set(1, 0, 1);
    const auto height = graph.Add(NodeKind::GRADIENT);
    const auto bump   = graph.Bump(ShaderLink{height, "value"}, 0.6f);
    mesh->SetMaterial(graph.Diffuse(0.8f, 0.f, bump));
    const auto dim      = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
    const auto prepared = renderer.ForwardPipelineBuildCount();
    mesh->scale_.Set(2, 1, 1);
    const auto wider = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
    mesh->scale_.Set(1, 1, 1);
    graph.Set(bump, "invert", true);
    mesh->SetMaterial(graph.Compile());
    const auto bright = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
    graph.Set(bump, "strength", 0.f);
    mesh->SetMaterial(graph.Compile());
    const auto flat  = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
    const auto built = renderer.ForwardPipelineBuildCount() - prepared;
    std::cout << "Bump light " << int(dim) << " scaled " << int(wider) << " flat " << int(flat)
              << " inverted " << int(bright) << " built " << built << " pipelines\n";
    Check(
        dim + 5 < wider && wider + 5 < flat && flat + 5 < bright && !built,
        "Raster bump lost scale, orientation or PSO reuse");

    /*
     * A tangent-space map retains its direction under positive nonuniform scale.
     * Unlike a height ramp, neither its tangent nor its bitangent carries length.
     */
    const auto texel  = graph.ImageTexture(std::make_shared<Texture>(
        Image{
             {1, 1},
             {206, 160, 214, 255}
    },
        TextureColorSpace::LINEAR));
    const auto mapped = graph.NormalMap(texel, 0.5f);
    key->position_.Set(1, 0.5f, 1);
    mesh->SetMaterial(graph.Diffuse(0.8f, 0.f, mapped));
    const auto reference = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
    mesh->scale_.Set(3, 1, 1);
    const auto stretched = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
    graph.Set(mapped, "convention", std::string{"DIRECTX"});
    mesh->SetMaterial(graph.Compile());
    const auto flipped = renderer.RenderToImage(scene, probe).pixels_.at(kCenter);
    std::cout << "Normal light " << int(reference) << " scaled " << int(stretched) << " flipped "
              << int(flipped) << '\n';
    Check(
        std::abs(int(reference) - int(stretched)) <= 1 && flipped > reference + 5,
        "Tangent normal changed with scale or ignored the green channel");
    Check(renderer.ForwardPipelineBuildCount() == prepared, "Normal parameters rebuilt the PSO");
    CheckForwardGgx(renderer);
    std::cout << "Verified raster " << int(backend) << " " << renderer.GetDriverName() << '\n';
}

#if defined(NXR_RENDER_HAS_D3D12)
/**
 * @brief Exercise the D3D12 surface bindings without requiring a live device or swap chain.
 * @throws std::runtime_error When the material tags, descriptor identities or relocations differ.
 */
void CheckD3D12Bindings() {
    namespace D3D = Detail::D3D;
    /*
     * One mask drives two complementary weights. The emitter needs its own
     * program and deliberately starts at a nonzero channel offset.
     */
    ShaderGraph graph;
    const auto  uv      = graph.Uv();
    const auto  checker = graph.Checker({1, 0, 0}, {0, 1, 0}, 2.f);
    graph.Connect(uv.first, uv.second, checker.first, "vector");
    const auto   mask    = graph.Multiply(graph.Output(checker, "value"), graph.LightPath());
    const auto   gain    = graph.Multiply(graph.LightPath(), 0.5f);
    const auto   emitter = graph.EmissionNode({0.1f, 0.4f, 0.7f}, gain);
    const auto   red     = graph.DiffuseNode({1, 0, 0});
    const auto   glossy  = graph.GlossyNode({0, 1, 0}, 0.47f);
    const auto   sheet   = graph.TranslucentNode({0.2f, 0.4f, 0.8f});
    const auto   lobes   = graph.AddShader(graph.MixShader(red, glossy, mask), emitter);
    const auto   root    = graph.AddShader(lobes, sheet);
    Detail::Draw draw{
        .geometry_ = std::make_shared<PlaneGeometry>(1, 1),
        .material_ = graph.Compile(root),
        .model_    = Detail::Matrix(1)};
    Check(D3D::UsesForwardSurface(draw.Material()), "Expected a D3D12 forward surface");

    /*
     * Freeze the keys while the draw still owns all borrowed texture views.
     * The base page and instruction stream occupy t12 and t16 respectively.
     */
    const auto maps = D3D::SurfaceMaps(draw.Material());
    const auto data = D3D::PackLighting(draw, false, maps, nullptr);
    const auto key  = D3D::CoreImages(maps);
    Check(data.angular_[0].x == 4 && data.angular_[0].w == -0.75f, "Bad D3D12 closure header");
    Check(key[0] && key[4] && key[0] != key[4], "Missing D3D12 page or program");
    Check(
        maps[5] == &Detail::ClosureLookup() && key[5] && key[5] != key[4] && !data.maps_[5],
        "Expected the D3D12 rank tile at t17 without enabling specular tint");
    Check(key == D3D::CoreImages(D3D::SurfaceMaps(draw.Material())), "Unstable D3D12 image key");
    const auto bytes = (*maps[4])->PixelBytes();
    const auto row   = [&](std::size_t index) {
        glm::vec4 value{};
        Check(index < bytes.size() / sizeof(value), "Invalid D3D12 program offset");
        std::memcpy(&value, bytes.data() + index * sizeof(value), sizeof(value));
        return value;
    };
    Check(row(0).x == 4, "D3D12 uniform and program disagree on the number of leaves");

    /*
     * Count all mask reads, then follow signed response references through
     * the optional optical metadata to the emission channel's own header.
     */
    unsigned masks = 0, programs = 0, transmitters = 0;
    for (unsigned i = 1; i <= 4; ++i) {
        const auto link = row(i);
        for (unsigned j = 0; j < unsigned(link.z); ++j) {
            const auto inst = row(unsigned(link.y) + j);
            if ((unsigned(inst.x) & Detail::kSvmOpMask) == unsigned(Detail::SvmOp::MASK)) {
                Check(inst.y > 0 && row(unsigned(inst.y)).x == 0, "Unrelocated mask");
                ++masks;
            }
        }
        const auto channels = row(unsigned(link.w) + 2);
        if (channels.w == 0) {
            continue;
        }
        auto offset = unsigned(std::abs(channels.w)) - 1;
        if (channels.w < 0) {
            if (row(offset).w == 8) {
                Check(row(offset + 1).y == 0, "D3D12 diffuse transmission triggered refraction");
                ++transmitters;
            }
            if (row(offset + 1).w == 0) {
                continue;
            }
            offset += 2;
        }
        const auto header = row(offset + 3);
        if (header.w == Detail::ViewResponse::kProgram) {
            const auto code = unsigned(row(offset + 3 + unsigned(header.x)).x);
            Check(
                header.y > 0 && (code & Detail::kSvmOpMask) == unsigned(Detail::SvmOp::LIGHT_PATH),
                "D3D12 emission offset did not reach Light Path");
            ++programs;
        }
    }
    Check(masks == 2 && programs == 1 && transmitters == 1, "Missing D3D12 closure programs");

    /*
     * Replacing the layered material must also invalidate its descriptor key.
     */
    draw.material_         = graph.Compile(emitter);
    const auto single      = D3D::SurfaceMaps(draw.Material());
    const auto replacement = D3D::CoreImages(single);
    Check(!replacement[5], "Standalone D3D12 program retained the rank tile");
    Check(replacement[4] && replacement[4] != key[4], "Stale D3D12 program image");
    Check(
        D3D::PackLighting(draw, false, single, nullptr).angular_[0].w == -0.875f,
        "Missing standalone D3D12 program");
    draw.material_   = graph.Compile(sheet);
    const auto plain = D3D::SurfaceMaps(draw.Material());
    Check(
        !draw.Material().Transmissive() && D3D::UsesForwardSurface(draw.Material()) &&
            D3D::PackLighting(draw, false, plain, nullptr).surface_.w == -9.f,
        "Missing standalone D3D12 translucent tag");
    std::cout << "Verified D3D12 material bindings, mask and emission offsets, diffuse "
                 "transmission and descriptor reuse\n";
}
#endif

/**
 * @brief Keep transport weights dynamic while folding only inputs fixed on primary rays.
 * @throws std::runtime_error If editing, switching ray type or varying distance gives stale data.
 */
void CheckForwardWeights() {
    /*
     * Compile before any mesh or device is known. Use separate scattering models so
     * mixing cannot reduce to an interpolation of two constant diffuse colors.
     */
    ShaderGraph graph;
    const auto  camera  = graph.LightPath();
    const auto  gain    = graph.Multiply(camera, 0.25f);
    const auto  first   = graph.DiffuseNode({1, 0, 0});
    const auto  second  = graph.GlossyNode({0, 0, 1}, 0.5f);
    const auto  root    = graph.MixShader(first, second, gain);
    const auto  before  = graph.Compile(root);
    const auto  weights = [](const MeshMaterial& material) -> const auto& {
        const auto* standard = material.Standard();
        Check(
            standard && standard->closures_ && standard->closures_->leaves_.size() == 2,
            "Missing independent forward weights");
        return standard->closures_->leaves_;
    };
    Detail::LightPathState bounce;
    bounce.Scatter(false, false, false);
    const auto& original = weights(before);
    Check(
        original[0].ForwardRows().empty() && original[1].ForwardRows().empty() &&
            original[0].forward_weight_ == 0.75f && original[1].forward_weight_ == 0.25f &&
            original[1].program_ && original[1].program_->Evaluate(3, 1, true, bounce).x == 0,
        "Forward folding leaked into secondary rays");

    /*
     * Replacing one socket changes the camera constant without mutating the older
     * snapshot. A glossy bounce must use the actual depth from its path state.
     */
    graph.Connect(graph.Output(camera, "rayDepth"), gain.first, "value");
    const auto  depth   = graph.Compile(root);
    const auto& byDepth = weights(depth);
    Check(
        byDepth[1].ForwardRows().empty() && byDepth[1].forward_weight_ == 0 &&
            byDepth[1].program_ && byDepth[1].program_->Evaluate(3, 1, true, bounce).x == 0.25f &&
            original[1].forward_weight_ == 0.25f,
        "Depth was frozen on the transport path");

    /*
     * Distance varies even within one camera draw. Fold the camera subexpression
     * while preserving the multiplier, clamp and complementary weight.
     */
    graph.Connect(camera, gain.first, "value");
    const auto product = graph.Multiply(gain, graph.Output(camera, "rayLength"));
    graph.Connect(product, root, "factor");
    const auto  spatial    = graph.Compile(root);
    const auto& byDistance = weights(spatial);
    for (const auto& leaf : byDistance) {
        Check(
            leaf.forward_program_ && leaf.program_ &&
                leaf.ForwardRows().size() < leaf.program_->Rows().size(),
            "Partial forward specialization lost or retained the entire branch");
        for (float distance : {0.5f, 2.f, 8.f}) {
            Check(
                leaf.forward_program_->Evaluate(distance, 1, true).x ==
                    leaf.program_->Evaluate(distance, 1, true).x,
                "Specialized distance expression differs from camera transport");
        }
    }
    Check(
        byDistance[1].forward_program_->Evaluate(2, 1, true).x == 0.5f &&
            byDistance[1].forward_program_->Evaluate(8, 1, true).x == 1.f,
        "Distance weight was treated as a uniform");
}

/**
 * @brief Time changing graph weights with full readback after warming a single forward PSO.
 * @tparam Target Hardware renderer exposing synchronous image readback.
 * @param renderer Initialized 1280 by 720 forward target.
 * @param backend Device label for the timing report.
 * @param eager Use the single general pipeline created during device initialization.
 * @param preset Forward baseline, original preset, or an isolated lighting or MSAA change.
 * @param directory Optional output for untimed image checks and a no-transfer timing run.
 * @throws std::exception For stale output, pipeline rebuilds or a failed frame capture.
 */
template <class Target>
void CheckClosurePlayback(
    Target&                      renderer,
    std::string_view             backend,
    bool                         eager     = false,
    std::string_view             preset    = "forward",
    const std::filesystem::path& directory = {}) {
    CheckForwardWeights();
    /*
     * Keep the high quality direct BRDF and explicitly control the extra compositor
     * passes. The legacy comparison reproduces the previous per-backend defaults.
     */
    constexpr int width = 1280, height = 720, frames = 60;
    Scene         scene;
    scene.SetHighQualityRendering(true);
    scene.SetSsaa({.samples_ = 1});
    if (preset != "legacy") {
        if (preset == "display") {
            renderer.UseDisplayOutput();
        } else {
            renderer.UseLinearOutput();
        }
        scene.SetPostEffects({});
        scene.SetMsaaSamples(preset == "msaa" ? 4 : 1);
        if (preset != "indirect") {
            scene.SetScreenSpaceIndirectLight(std::nullopt);
        }
        if (preset != "reflection") {
            scene.SetScreenSpaceReflections(std::nullopt);
        }
        if (preset != "occlusion") {
            scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
        }
    }
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 1.5f);
    sun->position_.Set(0.5f, 0.35f, 1);
    OrthographicCamera camera{-16.f / 9, 16.f / 9, 1, -1};
    camera.position_.Set(0, 0, 3);
    PlaybackMaterial playback;
    auto&            graph    = playback.graph_;
    const auto       geometry = std::make_shared<PlaneGeometry>(4, 2.5f);
    const auto       mesh     = scene.CreateChild<Mesh>(geometry, graph.Compile(playback.root_));
    const auto       center   = 4 * (width * (height / 2) + width / 2);
    const auto       prebuilt = renderer.ForwardPipelineBuildCount();
    auto             warm     = renderer.RenderToImage(scene, camera);
    const auto       builds   = renderer.ForwardPipelineBuildCount();
    if (preset == "spatial") {
        /*
         * Add a new hit-dependent socket only after the first draw. The camera
         * predicate is uniform but the interpolated X coordinate must stay live.
         * Warm its first frame before timing the same edits as the scalar control.
         */
        playback.ConnectSpatial();
        mesh->SetMaterial(graph.Compile(playback.root_));
        warm = renderer.RenderToImage(scene, camera);
        Check(
            renderer.ForwardPipelineBuildCount() == builds,
            "Adding a spatial closure weight changed the forward pipeline");
    }
    Check(
        eager ? prebuilt == 1 && builds == 1 : builds == prebuilt + 1,
        "Expected one shared closure PSO");
    /*
     * Run the same live edits twice in diagnostic mode. Both paths wait on the GPU.
     * Only the first maps an image to host memory. Keep filesystem work outside timing.
     */
    using Clock = std::chrono::steady_clock;
    Image      result;
    Image      middle;
    const auto measure = [&](bool transfer) {
        const auto start = Clock::now();
        for (int i = 1; i <= frames; ++i) {
            graph.Set(playback.gain_, "b", 0.1f + 0.8f * i / frames);
            mesh->SetMaterial(graph.Compile(playback.root_));
            if (transfer) {
                result = renderer.RenderToImage(scene, camera);
                if (i == frames / 2 && !directory.empty()) {
                    middle = std::move(result);
                }
            } else {
                renderer.RenderOffscreenAndWait(scene, camera);
            }
        }
        return std::chrono::duration<double>(Clock::now() - start).count();
    };
    const double elapsed = measure(true);
    Check(
        result.size_ == PixelSize{width, height} &&
            warm.pixels_.at(center) > result.pixels_.at(center) + 20 &&
            result.pixels_.at(center + 2) > warm.pixels_.at(center + 2) + 10,
        "Stale closure playback");
    Check(
        renderer.ForwardPipelineBuildCount() == builds, "Editing weights rebuilt the forward PSO");
    if (!directory.empty()) {
        /*
         * The no-transfer path owns the same frame plan and must keep the warmed PSO.
         * Capture the endpoints and halfway image for full-frame comparison across drivers.
         */
        renderer.RenderOffscreenAndWait(scene, camera);
        const double withoutCopy = measure(false);
        Check(renderer.ForwardPipelineBuildCount() == builds, "Offscreen playback rebuilt the PSO");
        Check(
            middle.pixels_ != warm.pixels_ && middle.pixels_ != result.pixels_,
            "The halfway frame was not updated");
        if (preset == "spatial") {
            /*
             * Average a full 64-row rank period at each edge so the reference test
             * sees the gradient independently of stochastic lobe selection.
             */
            const auto edge = [&](unsigned x) {
                unsigned total = 0;
                for (unsigned y = 0; y < 64; ++y) {
                    for (unsigned i = 0; i < 64; ++i) {
                        total += middle.pixels_.at(4 * (y * width + x + i));
                    }
                }
                return total;
            };
            Check(
                edge(0) > edge(width - 64) + 4 * 64 * 64,
                "The spatial factor did not change across the plane");
        }
        std::filesystem::create_directories(directory);
        const auto save = [&](const Image& image, std::string_view label) {
            Check(
                image.size_ == PixelSize{width, height} &&
                    image.pixels_.size() == 4 * width * height,
                "Incorrect playback readback extent");
            std::ofstream file;
            file.exceptions(std::ios::badbit | std::ios::failbit);
            file.open(directory / (std::string{label} + ".rgba"), std::ios::binary);
            file.write(reinterpret_cast<const char*>(image.pixels_.data()), image.pixels_.size());
            file.close();
        };
        save(warm, "initial");
        save(middle, "middle");
        save(result, "final");
        if (preset == "forward" || preset == "spatial") {
            /*
             * Recreate the exact three scalar edits outside both timed intervals.
             * Export the authored graph so Blender builds its own runtime materials.
             */
            const TraceOptions options{
                .size_ = {width, height},
                  .samples_per_pixel_ = 1, .max_bounces_ = 0
            };
            const auto write = [&](int frame, std::string_view label) {
                graph.Set(playback.gain_, "b", 0.1f + 0.8f * frame / frames);
                mesh->SetMaterial(graph.Compile(playback.root_));
                auto recorded = Detail::CaptureTraceScene(scene, camera, options);
                Detail::PrepareTraceGeometry(recorded, {});
                const auto path = directory / label;
                std::filesystem::create_directories(path);
                Detail::WritePacket(path, recorded, options);
            };
            write(0, "initial");
            write(frames / 2, "middle");
            write(frames, "final");
        }
        std::cout << "Playback " << preset << " " << frames << " " << elapsed * 1000 / frames << " "
                  << withoutCopy * 1000 / frames << " " << (builds - prebuilt) << " " << prebuilt
                  << " " << renderer.GetDriverName() << '\n';
        return;
    }
    /*
     * Change the number of lobes and insert a texture without changing render state.
     */
    const auto checker = graph.Checker({1, 0, 0}, {0, 1, 0}, 2.f);
    const auto uv      = graph.Uv();
    graph.Connect(uv.first, uv.second, checker.first, "vector");
    const auto varying = graph.Multiply(graph.Output(checker, "value"), playback.gain_);
    mesh->SetMaterial(graph.Compile(graph.MixShader(playback.red_, playback.blue_, varying)));
    const auto textured = renderer.RenderToImage(scene, camera);
    const auto left     = 4 * (width * (height / 4) + width / 4);
    const auto right    = left + 2 * width;
    Check(
        std::abs(int(textured.pixels_.at(left)) - int(textured.pixels_.at(right))) > 20 &&
            renderer.ForwardPipelineBuildCount() == builds,
        "Changing the graph lost its mask or rebuilt the PSO");
    /*
     * Emission programs start at the second channel header. Verify the
     * instruction offset with an equivalent constant-strength branch.
     */
    const Color glow{0.5f, 0.25f, 0.125f};
    const auto  constant = graph.EmissionNode(glow, 0.5f);
    const auto  dynamic  = graph.EmissionNode(glow, graph.Multiply(graph.LightPath(), 0.5f));
    mesh->SetMaterial(graph.Compile(graph.AddShader(playback.mix_, constant)));
    const auto reference = renderer.RenderToImage(scene, camera);
    mesh->SetMaterial(graph.Compile(graph.AddShader(playback.mix_, dynamic)));
    const auto evaluated = renderer.RenderToImage(scene, camera);
    for (unsigned channel = 0; channel < 3; ++channel) {
        Check(
            std::abs(
                int(reference.pixels_.at(center + channel)) -
                int(evaluated.pixels_.at(center + channel))) <= 1,
            "Emission program did not use its own channel offset");
    }
    Check(renderer.ForwardPipelineBuildCount() == builds, "Emission changed the graph PSO");

    /*
     * Mix two equal-energy diffuse lobes with a dynamic 3:1 split. Every
     * pixel must pick exactly one color, and every rank must occur sixteen
     * times. Start away from tile boundaries and check wrapping on both axes.
     */
    const auto first   = graph.DiffuseNode({1, 0, 0});
    const auto second  = graph.DiffuseNode({0, 0, 1});
    const auto quarter = graph.Multiply(graph.LightPath(), 0.25f);
    mesh->SetMaterial(graph.Compile(graph.MixShader(first, second, quarter)));
    const auto  selected = renderer.RenderToImage(scene, camera);
    const auto& tile     = Detail::ClosureLookup();
    Check(
        tile->ColorSpace() == TextureColorSpace::LINEAR && tile->IsRgba16f() &&
            tile->GetImage().size_ == PixelSize{64, 64} && tile->PixelBytes().size() == 32768,
        "Invalid closure rank storage");
    const auto                ranks = tile->PixelBytes();
    std::array<unsigned, 256> histogram{};
    unsigned                  blueCount = 0;
    for (int y = 21; y < 85; ++y) {
        for (int x = 17; x < 81; ++x) {
            const auto    index   = 4 * (width * y + x);
            const auto    address = 64 * ((height - y - 1) % 64) + x % 64;
            std::uint16_t bits{};
            std::memcpy(&bits, ranks.data() + 8 * address + 6, sizeof(bits));
            const float threshold = glm::unpackHalf1x16(bits);
            Check(threshold >= 0 && threshold < 1, "Out-of-range closure threshold");
            const auto rank = unsigned(threshold * 256);
            ++histogram[rank];
            const auto seed    = rank / 256.f + 1.f / 3.f;
            const bool useBlue = seed - std::floor(seed) < 0.25f;
            Check(
                selected.pixels_[index + (useBlue ? 2 : 0)] > 20 &&
                    selected.pixels_[index + (useBlue ? 0 : 2)] == 0,
                "Diffuse choice differs from the film-space closure rank");
            blueCount += useBlue;
        }
    }
    Check(
        std::ranges::all_of(histogram, [](unsigned n) { return n == 16; }),
        "Uneven closure rank tile");
    Check(blueCount == 1024, "Biased closure selection");
    Check(renderer.ForwardPipelineBuildCount() == builds, "Diffuse selection rebuilt the PSO");
    /*
     * Replace blue reflection with a spherical transmitter. Both lobes
     * must survive the selection. Moving the sun behind the surface
     * removes only red and keeps the transmitted brightness constant.
     */
    const auto scatter = graph.TranslucentNode({0, 0, 1});
    mesh->SetMaterial(graph.Compile(graph.AddShader(first, scatter)));
    const auto front = renderer.RenderToImage(scene, camera);
    sun->position_.Set(0.5f, 0.35f, -1);
    const auto back = renderer.RenderToImage(scene, camera);
    Check(
        front.pixels_.at(center) > 0 && front.pixels_.at(center + 2) > 0 &&
            back.pixels_.at(center) == 0 &&
            back.pixels_.at(center + 2) == front.pixels_.at(center + 2),
        "Diffuse reflection and transmission did not use independent lighting");
    Check(renderer.ForwardPipelineBuildCount() == builds, "Translucent graph rebuilt the PSO");
    std::cout << "Forward baseline, 1 sample, linear RGBA8, no screen lighting or post effects\n";
    std::cout << backend << " 1280x720 three lobes, 60 edits and synchronous readbacks, "
              << frames / elapsed << " FPS, " << 1000 * elapsed / frames << " ms/frame, "
              << builds - prebuilt << " new PSO, " << prebuilt << " prebuilt, 0 rebuilds\n";
}

/**
 * @brief Verify native procedural texture sampling and the optional reference image.
 * @param executable Empty for native-only tests or a trusted host path.
 */
void CheckCycles(const std::filesystem::path& executable) {
    auto               renderer = Host();
    Scene              scene;
    OrthographicCamera camera;
    camera.position_.Set(0, 0, 4);
    ShaderGraph graph;
    const auto  checker     = graph.Add(NodeKind::CHECKER);
    const auto  emission    = graph.Add(NodeKind::EMISSION);
    const auto  coordinates = graph.Add(NodeKind::COORDINATES);
    graph.Connect(coordinates, "uv", checker, "vector");
    graph.Set(checker, "scale", 4.f);
    graph.Set(checker, "colorA", Color{1, 0, 0, 1});
    graph.Set(checker, "colorB", Color{0, 1, 0, 1});
    graph.Connect(checker, "color", emission, "color");
    graph.SetSurface(emission);
    const auto mesh =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(1.8f, 1.8f), graph.Compile());
    const auto native = renderer.Render(scene, camera);
    Check(bool(native), native.error_);
    Check(
        std::ranges::any_of(native.linear_pixels_, [](Color c) { return c.r_ > 0.8f; }) &&
            std::ranges::any_of(native.linear_pixels_, [](Color c) { return c.g_ > 0.8f; }),
        "Missing native checks");
    if (executable.empty()) {
        return;
    }

    /*
     * A real procedure must yield both colors, independent of the node's default color.
     */
    renderer.options_.denoise_ = true;
    const auto result          = Detail::RenderCycles(scene, camera, renderer.options_, executable);
    Check(bool(result), result.error_);
    const auto& pixels = result.linear_pixels_;
    Check(
        result.denoised_ && std::ranges::any_of(pixels, [](Color c) { return c.r_ > 0.8f; }) &&
            std::ranges::any_of(pixels, [](Color c) { return c.g_ > 0.8f; }),
        "Cycles checker or OIDN missing");
    std::cout << "Verified Cycles procedural nodes and OIDN\n";
}

}

/**
 * @brief Run CPU checks plus optional device integration trials.
 * @param argc Argument count including the executable.
 * @param argv Optional device, raster or comparison arguments.
 * @return Zero on success, one on failed invariants or two on completed numerical mismatches.
 */
int main(int argc, char** argv) {
    using namespace XOS::Nerion;
    try {
        const std::string_view command         = argc > 1 ? argv[1] : "";
        const bool             vectorPlayback  = command == "--vector-displacement-playback";
        const bool             tangentPlayback = command == "--tangent-playback";
        const bool             namedPlayback   = command == "--named-attribute-playback";
        const bool             worldPlayback   = command == "--world-output-playback";
        const bool             toonPlayback    = command == "--toon-playback";
        const bool             surfacePlayback = toonPlayback || command == "--wireframe-playback";
        const bool displacementPlayback = vectorPlayback || tangentPlayback || namedPlayback ||
                                          command == "--displacement-playback";
        const auto operation = vectorPlayback    ? NodeKind::VECTOR_DISPLACEMENT
                               : namedPlayback   ? NodeKind::ATTRIBUTE
                               : tangentPlayback ? NodeKind::TANGENT
                                                 : NodeKind::DISPLACEMENT;
#if defined(NXR_RENDER_HAS_DAWN)
        if (argc == 2 && command == "--webgpu-shadow-playback") {
            Test::CheckShadowPlayback();
            return 0;
        }
        if (argc == 2 && command == "--dawn") {
            Test::CheckDawn();
            WebGpuRenderer small{48, 32, 1};
            Test::CheckGraphChanges(small, 0);
            return 0;
        }
        if (argc == 3 && (surfacePlayback || worldPlayback || displacementPlayback) &&
            std::string_view{argv[2]} == "dawn") {
            WebGpuRenderer renderer{1280, 720, 1};
            if (surfacePlayback) {
                Test::CheckSurfacePlayback(renderer, toonPlayback);
            } else if (worldPlayback) {
                Test::CheckWorldPlayback(renderer);
            } else {
                Test::CheckDisplacementPlayback(renderer, operation);
            }
            return 0;
        }
        if (argc == 2 && command == "--webgpu-playback") {
            WebGpuRenderer renderer{1280, 720, 1};
            Test::CheckClosurePlayback(renderer, "WebGPU", true);
            return 0;
        }
#endif
#if defined(NXR_RENDER_HAS_D3D12)
        if (argc == 2 && command == "--dx12-bindings") {
            Test::CheckD3D12Bindings();
            return 0;
        }
#endif
        const auto forwardDevice = [](std::string_view name) {
            if (name == "metal") {
                return Backend::METAL;
            }
            if (name == "gles") {
                return Backend::GLES;
            }
            if (name == "vulkan") {
                return Backend::VULKAN;
            }
            if (name == "dx12") {
                return Backend::D3D12;
            }
            return Backend::AUTOMATIC;
        };
        if ((argc == 5 || argc == 6) && command == "--playback-study") {
            /*
             * Isolate device and pipeline state across experiments. Native WebGPU chooses
             * coverage at pipeline creation, while other drivers read it from the scene.
             */
            const std::string_view      kind = argv[2], preset = argv[3];
            const std::filesystem::path directory{argv[4]};
            if (directory.empty() ||
                (preset != "legacy" && preset != "display" && preset != "forward" &&
                 preset != "spatial" && preset != "msaa" && preset != "indirect" &&
                 preset != "occlusion" && preset != "reflection")) {
                throw std::invalid_argument("Invalid playback study parameters");
            }
#if defined(NXR_RENDER_HAS_DAWN)
            if (kind == "dawn") {
                if (preset != "legacy" && preset != "display" && preset != "forward" &&
                    preset != "spatial" && preset != "msaa") {
                    throw std::invalid_argument("Dawn has no screen lighting compositor");
                }
                WebGpuRenderer renderer{
                    1280, 720, (preset == "legacy" || preset == "msaa") ? 4u : 1u};
                Test::CheckClosurePlayback(renderer, kind, true, preset, directory);
                return 0;
            }
#endif
            const auto backend = forwardDevice(kind);
            if (backend == Backend::AUTOMATIC) {
                throw std::invalid_argument("Unknown playback driver");
            }
            RealtimeRenderer renderer{
                1280,
                720,
                {.backend_ = backend, .angle_library_directory_ = argc == 6 ? argv[5] : ""}
            };
            Test::Check(renderer.GetBackend() == backend, "Unexpected playback driver");
            Test::CheckClosurePlayback(renderer, kind, false, preset, directory);
            return 0;
        }
        if (argc <= 4 && (command == "--closure-playback" || surfacePlayback || worldPlayback ||
                          displacementPlayback)) {
            const std::string_view kind    = argc >= 3 ? argv[2] : "metal";
            const auto             backend = forwardDevice(kind);
            if (backend == Backend::AUTOMATIC) {
                throw std::invalid_argument("Unknown playback backend");
            }
            RealtimeRenderer renderer{
                1280,
                720,
                {.backend_ = backend, .angle_library_directory_ = argc == 4 ? argv[3] : ""}
            };
            if (renderer.GetBackend() != backend) {
                throw std::runtime_error("Unexpected playback backend");
            }
#if defined(NXR_RENDER_HAS_D3D12)
            if (backend == Backend::D3D12) {
                Test::CheckD3D12Bindings();
            }
#endif
            if (surfacePlayback) {
                Test::CheckSurfacePlayback(renderer, toonPlayback);
            } else if (worldPlayback) {
                Test::CheckWorldPlayback(renderer);
            } else if (displacementPlayback) {
                Test::CheckDisplacementPlayback(renderer, operation);
            } else {
                Test::CheckClosurePlayback(renderer, kind);
            }
            return 0;
        }
        if ((argc == 4 || argc == 5) &&
            (command == "--programs" || command == "--group-audit" ||
             command == "--closure-audit" || command == "--camera-audit" ||
             command == "--transform-audit" || command == "--displacement-audit" ||
             command == "--vector-displacement-audit" || command == "--tangent-audit" ||
             command == "--wireframe-perspective" || command == "--world-output-audit" ||
             command == "--wireframe-audit" || command == "--named-attribute-audit" ||
             command == "--object-audit" || command == "--color-audit" ||
             command == "--attribute-audit" || command == "--geometry-audit" ||
             command == "--translucent-audit" || command == "--toon-audit" ||
             command == "--toon-normal-audit" || command == "--toon-shadow-audit" ||
             command == "--refraction-audit" || command == "--metallic-audit" ||
             command == "--audit-trace" || command == "--audit")) {
            const std::string_view kind{argv[3]};
            const auto             backend = forwardDevice(kind);
            const auto*            angle   = argc == 5 ? argv[4] : "";
            const auto             device  = kind == "metal-rt" ? TraceBackend::METAL_RAY_TRACING
                                             : kind == "metal-compute" ? TraceBackend::METAL_COMPUTE
                                             : kind == "webgpu" ? TraceBackend::WEBGPU_COMPUTE
                                             : kind == "vulkan-compute" ? TraceBackend::VULKAN_COMPUTE
                                             : kind == "vulkan-rt" ? TraceBackend::VULKAN_RAY_TRACING
                                             : kind == "dx12-compute" ? TraceBackend::D3D12_COMPUTE
                                             : kind == "dx12-rt" ? TraceBackend::D3D12_RAY_TRACING
                                             : kind == "cuda"    ? TraceBackend::CUDA
                                             : kind == "cpu" || backend != Backend::AUTOMATIC || kind == "dawn"
                                                 ? TraceBackend::CPU
                                                 : throw std::invalid_argument("Unknown program audit device");
            if (command == "--audit-trace") {
                if (device == TraceBackend::CPU || argc != 4) {
                    throw std::invalid_argument("Expected a GPU trace backend");
                }
                Test::WriteNodeAudit(argv[2], Backend::AUTOMATIC, {}, 1, device);
            } else if (command == "--audit") {
                if (backend == Backend::AUTOMATIC && kind != "dawn") {
                    throw std::invalid_argument("Expected a raster backend");
                }
                Test::WriteNodeAudit(argv[2], backend, angle, 1, TraceBackend::CPU, kind == "dawn");
            } else if (command == "--group-audit") {
                Test::WriteGroupAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (
                command == "--transform-audit" || command == "--displacement-audit" ||
                command == "--vector-displacement-audit" || command == "--tangent-audit") {
                Test::WriteSpaceAudit(
                    argv[2],
                    backend,
                    device,
                    kind == "dawn",
                    angle,
                    command == "--tangent-audit"               ? NodeKind::TANGENT
                    : command == "--vector-displacement-audit" ? NodeKind::VECTOR_DISPLACEMENT
                    : command == "--displacement-audit"        ? NodeKind::DISPLACEMENT
                                                               : NodeKind::VECTOR_TRANSFORM);
            } else if (command == "--world-output-audit") {
                if (argc != 4 || backend != Backend::AUTOMATIC || kind == "dawn") {
                    throw std::invalid_argument("Expected a world trace backend");
                }
                Test::WriteWorldAudit(argv[2], device);
            } else if (command == "--wireframe-audit" || command == "--wireframe-perspective") {
                Test::WriteWireframeAudit(
                    argv[2],
                    backend,
                    device,
                    kind == "dawn",
                    angle,
                    command == "--wireframe-perspective");
            } else if (command == "--named-attribute-audit") {
                Test::WriteNamedAttributeAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (command == "--object-audit") {
                Test::WriteObjectInfoAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (command == "--color-audit") {
                Test::WriteVertexColorAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (command == "--attribute-audit") {
                Test::WriteAttributeAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (command == "--geometry-audit") {
                Test::WriteGeometryAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (command == "--camera-audit") {
                Test::WriteCameraAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (command == "--metallic-audit") {
                Test::WriteMetallicAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (
                command == "--toon-audit" || command == "--toon-normal-audit" ||
                command == "--toon-shadow-audit") {
                Test::WriteToonAudit(
                    argv[2],
                    backend,
                    device,
                    kind == "dawn",
                    angle,
                    command != "--toon-normal-audit",
                    command == "--toon-shadow-audit");
            } else if (command == "--refraction-audit") {
                Test::WriteRefractionAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (command == "--translucent-audit") {
                Test::WriteTranslucentAudit(argv[2], backend, device, kind == "dawn", angle);
            } else if (command == "--closure-audit") {
                Test::WriteClosureAudit(argv[2], backend, device, kind == "dawn", angle);
            } else {
                Test::WriteProgramAudit(argv[2], backend, device, kind == "dawn", angle);
            }
            return 0;
        }
        if (argc == 3 && command == "--viewport") {
            Test::CaptureViewport(argv[2]);
            return 0;
        }
        if (argc == 3 && command == "--refraction") {
            Test::CheckGgx(TraceBackend::CPU, argv[2]);
            Test::CheckLightPath(TraceBackend::CPU, argv[2]);
            Test::CheckClosures(TraceBackend::CPU, argv[2]);
            return 0;
        }
        if (argc == 2 && command == "--refraction-devices") {
            for (const auto backend :
                 {TraceBackend::METAL_COMPUTE,
                  TraceBackend::METAL_RAY_TRACING,
                  TraceBackend::VULKAN_COMPUTE,
                  TraceBackend::VULKAN_RAY_TRACING,
                  TraceBackend::WEBGPU_COMPUTE,
                  TraceBackend::D3D12_COMPUTE,
                  TraceBackend::D3D12_RAY_TRACING,
                  TraceBackend::CUDA}) {
                if (Renderer::CheckBackend(backend).available_) {
                    Test::CheckGgx(backend, {});
                    Test::CheckLightPath(backend);
                    Test::CheckClosures(backend);
                }
            }
            return 0;
        }
        if (argc == 2 && command == "--groups") {
            Test::CheckGroupState();
            Test::CheckClosures(TraceBackend::CPU);
            return 0;
        }
        if (argc == 3 && command == "--anisotropy") {
            Test::CheckAnisotropy(TraceBackend::CPU, argv[2]);
            return 0;
        }
        if (argc == 3 && command == "--angular") {
            Test::CheckAngular(TraceBackend::CPU, argv[2]);
            return 0;
        }
        if (argc == 2 && command == "--webgpu-closures") {
            Test::CheckClosures(TraceBackend::WEBGPU_COMPUTE);
            return 0;
        }
        if (argc == 2 && command == "--closures-devices") {
            for (const auto backend :
                 {TraceBackend::METAL_COMPUTE,
                  TraceBackend::METAL_RAY_TRACING,
                  TraceBackend::VULKAN_COMPUTE,
                  TraceBackend::VULKAN_RAY_TRACING,
                  TraceBackend::D3D12_COMPUTE,
                  TraceBackend::D3D12_RAY_TRACING,
                  TraceBackend::CUDA,
                  TraceBackend::WEBGPU_COMPUTE}) {
                if (Renderer::CheckBackend(backend).available_) {
                    Test::CheckClosures(backend);
                }
            }
            return 0;
        }
        if (argc == 3 && command == "--closures") {
            Test::CheckClosures(TraceBackend::CPU, argv[2]);
            return 0;
        }
        if (argc == 3 && command == "--light-path") {
            Test::CheckProjectedEmitter();
            Test::CheckLightPath(TraceBackend::CPU, argv[2]);
            return 0;
        }
        if (argc == 3 && command == "--falloff") {
            Test::CheckFalloff(TraceBackend::CPU, argv[2]);
            return 0;
        }
        if (argc == 3 && (command == "--audit" || command == "--audit-direct")) {
            Test::WriteNodeAudit(
                argv[2], Backend::AUTOMATIC, {}, command == "--audit-direct" ? 0 : 1);
            return 0;
        }
        if (argc > 2 && command == "--raster") {
            const auto backend = forwardDevice(argv[2]);
            if (backend == Backend::AUTOMATIC) {
                throw std::invalid_argument("Unknown raster backend");
            }
            const auto* angle = argc > 3 ? argv[3] : "";
            Test::CheckRaster(backend, angle);
            Test::CheckViewport(backend, angle);
            Test::CheckWarmup(backend, angle);
            return 0;
        }
        if (argc == 3 && command == "--film") {
            Test::CheckFilm(TraceBackend::CPU, argv[2]);
            return 0;
        }
        std::ofstream         textureReport;
        bool                  devices = false;
        std::filesystem::path cycles, operatorReport;
        for (int i = 1; i < argc; ++i) {
            const std::string_view option{argv[i]};
            if (option == "--devices") {
                devices = true;
            } else if (option == "--cycles" && i + 1 < argc) {
                cycles = argv[++i];
            } else if (option == "--texture-report" && i + 1 < argc) {
                textureReport.open(std::filesystem::path{argv[++i]});
                Test::Check(textureReport.is_open(), "Cannot create path texture report");
            } else if (option == "--operator-report" && i + 1 < argc) {
                operatorReport = argv[++i];
            } else {
                throw std::invalid_argument("Unexpected test argument");
            }
        }
        Test::CheckLayers();
        Test::CheckMasks();
        Test::CheckSpace();
        Test::CheckObjectCapture();
        Test::CheckTransformCapture();
        Test::CheckDisplacementField();
        Test::CheckVectorOffsetCapture();
        Test::CheckNamedAttributeCapture();
        Test::CheckWireframeField();
        Test::CheckTangentCapture();
        Test::CheckModel();
        Test::CheckPhotometry();
        Test::CheckHdrSource();
        Test::CheckWorld();
        Test::CheckWorldOutputs();
        Test::CheckPostGraph();
        Test::CheckConductors();
        Test::CheckGroupState();
        Test::CheckBakeReuse();
        Test::CheckPipelineLru();
        Test::CheckPipelineSharing();
        Test::CheckRender(TraceBackend::CPU);
        Test::CheckProcedural(TraceBackend::CPU);
        Test::CheckNoise(TraceBackend::CPU);
        Test::CheckCellular(TraceBackend::CPU);
        Test::CheckSpectrum(TraceBackend::CPU);
        Test::CheckGgx(TraceBackend::CPU, cycles);
        Test::CheckGraphNormals(TraceBackend::CPU, cycles);
        Test::CheckAngular(TraceBackend::CPU, cycles);
        Test::CheckTraceImages(TraceBackend::CPU);
        auto* textureResults = textureReport.is_open() ? &textureReport : nullptr;
        Test::CheckImageGrid(TraceBackend::CPU, textureResults);
        Test::CheckFalloffBindings();
        Test::CheckFalloff(TraceBackend::CPU, cycles);
        Test::CheckProjectedEmitter();
        Test::CheckLightPath(TraceBackend::CPU, cycles);
        Test::CheckClosures(TraceBackend::CPU, cycles);
        Test::CheckLens(TraceBackend::CPU);
        Test::CheckFilm(TraceBackend::CPU, cycles);
        const bool operatorsMatch = Test::CheckOperators(cycles, operatorReport);
        Test::CheckCycles(cycles);
        if (devices) {
            for (const auto backend :
                 {TraceBackend::METAL_COMPUTE,
                  TraceBackend::METAL_RAY_TRACING,
                  TraceBackend::VULKAN_COMPUTE,
                  TraceBackend::VULKAN_RAY_TRACING,
                  TraceBackend::D3D12_COMPUTE,
                  TraceBackend::D3D12_RAY_TRACING,
                  TraceBackend::WEBGPU_COMPUTE,
                  TraceBackend::CUDA}) {
                const auto support = Renderer::CheckBackend(backend);
                if (support.available_) {
                    Test::CheckRender(backend);
                    Test::CheckProcedural(backend);
                    Test::CheckNoise(backend);
                    Test::CheckCellular(backend);
                    Test::CheckSpectrum(backend);
                    Test::CheckGgx(backend, {});
                    Test::CheckGraphNormals(backend, {});
                    Test::CheckAngular(backend);
                    Test::CheckTraceImages(backend);
                    Test::CheckImageGrid(backend, textureResults);
                    Test::CheckFalloff(backend);
                    Test::CheckLightPath(backend);
                    Test::CheckClosures(backend);
                    Test::CheckLens(backend);
                    Test::CheckFilm(backend, {});
                } else {
                    std::cout << "Unavailable " << int(backend) << " " << support.reason_ << '\n';
                }
            }
        }
        return operatorsMatch ? 0 : 2;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}

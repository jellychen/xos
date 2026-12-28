/**
 * @file reflected-image-tests.cc
 * @brief Check texture-driven emission through a pair of total internal reflections.
 */

#include "reflected-image-tests.h"
#include "../../components/nerion-render/render.h"

#include <glm/gtc/packing.hpp>

#include <array>
#include <cstdint>
#include <iostream>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/*
 * A four-column palette spans the camera, first reflection, second
 * reflection and shifted second reflection. Alpha identifies the column
 * of another lookup. Every channel is exactly representable in binary16.
 */
using Palette = std::array<glm::vec4, 8>;
constexpr Palette kOriginal{
    {{1, 0, 0, 0.375f},
     {0, 1, 0, 0.625f},
     {0, 0, 4, 0.125f},
     {2, 0, 1, 0.875f},
     {0, 2, 0, 0.875f},
     {1, 1, 0, 0.125f},
     {2, 0, 0, 0.375f},
     {0, 1, 2, 0.625f}}
};
constexpr Palette kNext{
    {{0, 1, 2, 0.625f},
     {0, 2, 1, 0.875f},
     {2, 1, 0, 0.375f},
     {1, 0, 2, 0.125f},
     {1, 0, 2, 0.25f},
     {4, 1, 0, 0.75f},
     {0, 1, 1, 0.5f},
     {1, 2, 0, 0.25f}}
};

/**
 * @brief Store an unassociated RGBA palette with discrete texel selection.
 * @param palette Two rows of scene-linear colors in scanline order.
 * @return Immutable image shared across material publications.
 */
std::shared_ptr<const Texture> MakePalette(const Palette& palette) {
    std::vector<std::uint16_t> words;
    words.reserve(palette.size() * 4);
    for (const auto& color : palette) {
        for (unsigned channel = 0; channel < 4; ++channel) {
            words.push_back(glm::packHalf1x16(color[channel]));
        }
    }
    constexpr TextureSampling kPoint{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_  = TextureSampling::Filter::NEAREST};
    return Texture::FromRgba16f({4, 2}, std::move(words), kPoint);
}

/**
 * @brief Evaluate the two emission lobes using independently selected texels.
 * @param first Mesh row and glossy depth select this color.
 * @param second First alpha and reflection flag select this color and mix factor.
 * @param depth Actual number of reflected segments before the panel.
 * @return Expected unclipped scene-linear radiance.
 */
glm::vec3 Blend(glm::vec4 first, glm::vec4 second, unsigned depth) {
    return glm::mix(glm::vec3{first} * 0.5f, glm::vec3{second} * float(depth + 1), second.a);
}

/**
 * @brief Compare all pixels of an orthographic crop against two constant bands.
 * @param renderer Shared frame cache and selected device.
 * @param scene Mirrors and the current material snapshot.
 * @param camera Lens selecting the entry point along the folded path.
 * @param bounces Maximum number of reflections permitted for this frame.
 * @param label Identifies the material publication or camera in a failure.
 * @param upper Expected radiance above the horizontal texture seam.
 * @param lower Expected radiance below the seam.
 * @throws std::runtime_error On substitution, failed integration or a pixel mismatch.
 */
void CheckBands(
    Renderer&                 renderer,
    const Scene&              scene,
    const OrthographicCamera& camera,
    unsigned                  bounces,
    const char*               label,
    glm::vec3                 upper,
    glm::vec3                 lower) {
    constexpr unsigned kWidth = 8, kHeight = 4;
    renderer.SetSize(kWidth, kHeight);
    renderer.SetSampling(2, bounces);
    const auto frame = renderer.Render(scene, camera);
    if (!frame) {
        throw std::runtime_error(frame.error_);
    }
    const auto device = renderer.options_.backend_;
    if (frame.backend_ != device || frame.gpu_integration_ != (device != TraceBackend::CPU) ||
        frame.linear_pixels_.size() != kWidth * kHeight) {
        throw std::runtime_error("Unexpected reflected image device or extent");
    }

    /*
     * A horizontal seam at the center falls between pixel rows. Neither
     * mirror rotates the Y axis, so the bands retain their order.
     */
    for (unsigned i = 0; i < frame.linear_pixels_.size(); ++i) {
        const auto      expected = i < kWidth * kHeight / 2 ? upper : lower;
        const auto      pixel    = frame.linear_pixels_[i];
        const glm::vec3 actual{pixel.r_, pixel.g_, pixel.b_};
        if (pixel.a_ != 1.f || !(glm::length(actual - expected) < 1.e-4f)) {
            throw std::runtime_error(
                std::string{label} + " pixel " + std::to_string(i) + " expected RGB " +
                std::to_string(expected.r) + " " + std::to_string(expected.g) + " " +
                std::to_string(expected.b) + " got " + std::to_string(pixel.r_) + " " +
                std::to_string(pixel.g_) + " " + std::to_string(pixel.b_) + " alpha " +
                std::to_string(pixel.a_));
        }
    }
}

/**
 * @brief Guard direct lighting at the silhouette of a foreground panel.
 * @param renderer Device shared with the reflected texture checks.
 * @throws std::runtime_error If an unobstructed strip darkens or a genuine blocker leaks light.
 */
void CheckShadowEdge(Renderer& renderer) {
    /*
     * Translating the scene along X increases the roundoff bound. A
     * displacement along the tilted receiver normal would then move
     * a camera-aligned light query across the panel edge at Y = 0.
     */
    constexpr float kX    = 2048.f;
    constexpr float kCrop = 1.f / 1024.f;
    constexpr float kPi   = std::numbers::pi_v<float>;
    ShaderGraph     graph;
    Scene           scene;
    const auto      quad     = std::make_shared<PlaneGeometry>(2, 2);
    const auto      white    = graph.Diffuse({1, 1, 1});
    const auto      receiver = scene.CreateChild<Mesh>(quad, white);
    receiver->position_.Set(kX, 0, 0);
    receiver->rotation_.Set(-kPi / 4, 0, 0);
    const auto panel = scene.CreateChild<Mesh>(quad, graph.Diffuse({0, 0, 0}));
    panel->position_.Set(kX, 1, 1);
    const auto sun =
        scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, kPi * std::numbers::sqrt2_v<float>);
    sun->position_.Set(0, 0, 1);
    OrthographicCamera camera{-2 * kCrop, 2 * kCrop, kCrop, -kCrop};
    camera.position_.Set(kX, 0, 3);
    CheckBands(renderer, scene, camera, 0, "Unobstructed silhouette", {}, glm::vec3{1.f});

    /*
     * A slight rotation now places every receiver sample in shadow.
     */
    sun->position_.Set(0, 4 * kCrop, 1);
    CheckBands(renderer, scene, camera, 0, "Occluded silhouette", {}, {});
}

}

/**
 * @brief Compare a material seen directly and after one or two exact reflections.
 * @param backend Required native or compute path tracer.
 * @throws std::runtime_error On incorrect transport, image selection or snapshot reuse.
 */
void CheckReflectedImages(TraceBackend backend) {
    /*
     * At 45 degrees a relative IOR of one half guarantees total internal
     * reflection. The two white delta boundaries fold -Z to +X and back
     * to -Z without attenuating the path or adding a direct lighting lobe.
     */
    Scene       scene;
    ShaderGraph boundary;
    const auto  glass = boundary.GlassNode({1, 1, 1}, 0.f, 0.5f);
    boundary.SetProperty(glass, "distribution", std::string{"GGX"});
    const auto      mirror = boundary.Compile(glass);
    const auto      plane  = std::make_shared<PlaneGeometry>(2, 2);
    const auto      entry  = scene.CreateChild<Mesh>(plane, mirror);
    const auto      exit   = scene.CreateChild<Mesh>(plane, mirror);
    constexpr float kTilt  = std::numbers::pi_v<float> / 4;
    entry->rotation_.Set(0, kTilt, 0);
    exit->rotation_.Set(0, -3 * kTilt, 0);
    exit->position_.Set(3, 0, 0);

    /*
     * Share one physical image at two different coordinates. A one-texel
     * bake cannot reproduce the path-dependent column and both mesh rows.
     */
    ShaderGraph graph;
    graph.SetBakeSize({1, 1});
    const auto source = MakePalette(kOriginal);
    const auto path   = graph.LightPath();
    const auto depth  = graph.Output(path, "glossyDepth");
    const auto phase  = graph.Math("MULTIPLY_ADD", depth, 0.25f, 0.125f);
    const auto v      = graph.SplitXyz(graph.Uv())[1];
    const auto first  = graph.ImageTexture(source, graph.Xyz(phase, v, 0.f));
    const auto row = graph.Math("MULTIPLY_ADD", graph.Output(path, "isReflectionRay"), 0.5f, 0.25f);
    const auto second =
        graph.ImageTexture(source, graph.Xyz(graph.Output(first, "alpha"), row, 0.f));
    const auto dim     = graph.EmissionNode(first, 0.5f);
    const auto bright  = graph.EmissionNode(second, graph.Sum(graph.Output(path, "rayDepth"), 1.f));
    const auto initial = graph.Compile(graph.MixShader(dim, bright, graph.Output(second, "alpha")));
    const auto panel   = scene.CreateChild<Mesh>(plane, initial);
    panel->position_.Set(3, 0, -3);

    /*
     * Place the camera directly on each segment. The offset within the
     * middle segment keeps its near plane clear of the first boundary.
     */
    Renderer renderer;
    renderer.options_.backend_ = backend;
    OrthographicCamera camera{-0.5f, 0.5f, 0.25f, -0.25f};
    camera.position_.Set(3, 0, -1.5f);
    CheckBands(
        renderer,
        scene,
        camera,
        0,
        "Direct image",
        Blend(kOriginal[0], kOriginal[1], 0),
        Blend(kOriginal[4], kOriginal[3], 0));
    camera.position_.Set(1.5f, 0, 0);
    camera.LookAt(3, 0, 0);
    CheckBands(
        renderer,
        scene,
        camera,
        1,
        "Single reflection",
        Blend(kOriginal[1], kOriginal[6], 1),
        Blend(kOriginal[5], kOriginal[4], 1));
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);
    CheckBands(renderer, scene, camera, 1, "Truncated reflection", {}, {});
    const auto upper = Blend(kOriginal[2], kOriginal[4], 2);
    const auto lower = Blend(kOriginal[6], kOriginal[5], 2);
    CheckBands(renderer, scene, camera, 2, "Double reflection", upper, lower);

    /*
     * Split the shared view by replacing the second image. Then change the
     * first lookup's offset and verify that restoring the old publication
     * recovers both its aliasing and its original path-dependent parameters.
     */
    graph.SetImage(second, MakePalette(kNext));
    panel->SetMaterial(graph.Compile());
    CheckBands(
        renderer,
        scene,
        camera,
        2,
        "Reflected texture replacement",
        Blend(kOriginal[2], kNext[4], 2),
        Blend(kOriginal[6], kNext[5], 2));
    graph.Set(phase, "c", 0.375f);
    panel->SetMaterial(graph.Compile());
    CheckBands(
        renderer,
        scene,
        camera,
        2,
        "Reflected coordinate edit",
        Blend(kOriginal[3], kNext[7], 2),
        Blend(kOriginal[7], kNext[6], 2));
    panel->SetMaterial(initial);
    CheckBands(renderer, scene, camera, 2, "Reflected snapshot restore", upper, lower);
    std::cout << "Reflected images device " << int(backend)
              << " 7 frames, depth 0/1/2 and snapshot restore verified\n";
    CheckShadowEdge(renderer);
    std::cout << "Shadow edge device " << int(backend) << " clear and occluded strips verified\n";
}

}

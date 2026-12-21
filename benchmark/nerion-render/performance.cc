/**
 * @file performance.cc
 * @brief Measure graph editing and warmed rendering with a shared scene packet.
 */

#include "../../components/nerion-render/render.h"
#include "reference/packet.h"
#include "../../common/json/nlohmann/json.hpp"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <numeric>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::Test {

/**
 * @brief Use a monotonic timer for all wall-clock samples.
 */
using Clock = std::chrono::steady_clock;

/**
 * @brief Measure a dependency chain and repeated immutable material publication separately.
 * @throws std::runtime_error When native lowering fails.
 */
void MeasureGraph() {
    /*
     * Add one math node per edit, then publish the unchanged result many times as
     * when binding a shared material to many meshes.
     */
    constexpr unsigned kDepth = 512, kCopies = 256;
    ShaderGraph        graph;
    auto               prior = graph.Add(NodeKind::NUMBER);
    graph.SetOutput(prior, "value", 0.5f);
    const auto begin = Clock::now();
    for (unsigned i = 0; i < kDepth; ++i) {
        const auto next = graph.Add(NodeKind::MATH);
        graph.Set(next, "b", 0.f);
        graph.Connect(prior, "value", next, "value");
        prior = next;
    }
    const auto bsdf = graph.Add(NodeKind::PRINCIPLED);
    graph.Connect(prior, "value", bsdf, "roughness");
    graph.SetSurface(bsdf);
    const auto built = Clock::now();
    for (unsigned i = 0; i < kCopies; ++i) {
        const auto material = graph.Compile();
        if (!material.Standard() || material.Standard()->roughness_ != 0.5f) {
            throw std::runtime_error("Incorrect material graph result");
        }
    }
    const auto end = Clock::now();
    std::cout << "graph build ms "
              << std::chrono::duration<double, std::milli>(built - begin).count() << " publish x"
              << kCopies << " ms " << std::chrono::duration<double, std::milli>(end - built).count()
              << '\n';
}

/**
 * @brief Declare a banded material with correlated reflectance and roughness.
 * @param tint Main pigment of this sphere.
 * @return Surface usable by raster, native tracing and the independent reference.
 */
MeshMaterial Striped(Color tint) {
    ShaderGraph graph;
    graph.SetBakeSize({512, 64});
    const auto uv   = graph.Add(NodeKind::UV_MAP);
    const auto wave = graph.Add(
        NodeKind::WAVE,
        {
            {"vector", ShaderLink{uv, "uv"}},
            {  "axis",                  "X"},
            { "scale",                 2.4f},
            { "phase",                 0.2f}
    });
    const auto ramp = graph.Add(
        NodeKind::COLOR_RAMP,
        {
            {"factor", ShaderLink{wave, "value"}}
    });
    graph.SetRamp(
        ramp,
        std::array{
            RampStop{    0, {0.03f, 0.04f, 0.05f}},
            RampStop{0.55f,                  tint},
            RampStop{    1,  {0.92f, 0.8f, 0.53f}}
    });
    const auto rough = graph.Add(
        NodeKind::MAP_RANGE,
        {
            {"value", ShaderLink{wave, "value"}},
            {"toMin",                      0.2f},
            {"toMax",                     0.85f}
    });
    const auto bsdf = graph.Add(
        NodeKind::PRINCIPLED,
        {
            {"baseColor",  ShaderLink{ramp, "color"}},
            {"roughness", ShaderLink{rough, "value"}}
    });
    return graph.Compile(bsdf);
}

/**
 * @brief Choose the three sphere materials independently from the animated ground.
 */
enum class Finish {
    /**
     * @brief Uniform pigment and roughness per sphere.
     */
    SOLID,

    /**
     * @brief Wave bands modulate pigment and roughness.
     */
    STRIPED,

    /**
     * @brief Planar and spatial Gabor signals drive spectral colors.
     */
    SPECTRAL,

    /**
     * @brief Voronoi textures with a fractional radial coordinate transform.
     */
    CELLULAR,

    /**
     * @brief Spatial multifractals with an animated fourth coordinate on the ground.
     */
    FRACTAL,

    /**
     * @brief One floating-point environment shared by the sky and indirect illumination.
     */
    WORLD,

    /**
     * @brief Animate a projected photometric distribution over a diffuse receiver.
     */
    PHOTOMETRY,

    /**
     * @brief Vary emitter smoothing over a stable texture and a moving perspective camera.
     */
    FALLOFF
};

/**
 * @brief Share a Type C profile between a high-range emission map and its animated gain.
 * @param graph Material editor retained across frames.
 * @param surface Principled ground surface receiving the projection.
 * @throws std::invalid_argument For malformed measurements or graph connections.
 */
void ProjectPhotometry(ShaderGraph& graph, ShaderNodeId surface) {
    /*
     * A pair of broad lobes with different off-axis falloff exercises both
     * angular axes. Both references receive the original unfiltered LM-63 text.
     */
    static const auto profile = IesProfile::Parse(
        "IESNA:LM-63-2002\n[TEST] Two lobes\nTILT=NONE\n"
        "1 -1 1 8 4 1 2 0.01 0.01 0\n1 1 16\n"
        "0 8 16 25 34 45 65 90\n0 32 62 90\n"
        "18 15 9 3 1 0.5 0 0\n"
        "18 14 8 4 2 1 0.5 0\n"
        "18 18 22 20 14 3 1 0\n"
        "18 24 37 40 30 14 0.5 0\n");
    graph.SetBakeSize({512, 512});
    const auto beam = graph.IesTexture(profile, graph.UvDirection(147.f));
    graph.Connect(beam.first, beam.second, surface, "emissionStrength");
    graph.Set(surface, "emissionColor", Color{0.16f, 0.16f * 0.42f, 0.16f * 0.12f});
}

/**
 * @brief Linear exposure multiplier for the original studio radiance.
 */
constexpr float kWorldStrength = 0.7f;

/**
 * @brief Generate a Y-up HDR latitude-longitude map with two asymmetric soft lights.
 * @return Immutable linear texture in the same row order as the reference packet.
 * @throws std::invalid_argument If the texture layout is invalid.
 */
std::shared_ptr<const Texture> StudioPanorama() {
    constexpr PixelSize        kSize{256, 128};
    constexpr float            kPi  = std::numbers::pi_v<float>;
    const auto                 key  = glm::normalize(glm::vec3{-1.f, 0.65f, 0.4f});
    const auto                 fill = glm::normalize(glm::vec3{1.f, 0.45f, -0.8f});
    std::vector<std::uint16_t> pixels;
    pixels.reserve(kSize.width_ * kSize.height_ * 4);
    for (int y = 0; y < kSize.height_; ++y) {
        const float angle  = (y + 0.5f) * kPi / kSize.height_;
        const auto  height = std::cos(angle);
        const auto  radius = std::sin(angle);
        for (int x = 0; x < kSize.width_; ++x) {
            const float     phi = (x + 0.5f) * 2.f * kPi / kSize.width_ - kPi;
            const glm::vec3 ray{radius * std::cos(phi), height, radius * std::sin(phi)};
            const auto      sky = glm::mix(
                glm::vec3{0.025f, 0.03f, 0.045f},
                glm::vec3{0.26f, 0.37f, 0.66f},
                glm::smoothstep(-0.35f, 0.6f, height));
            const auto rgb =
                sky + glm::vec3{8.f, 5.f, 3.f} * std::exp(64.f * (glm::dot(key, ray) - 1.f)) +
                glm::vec3{2.f, 3.f, 5.f} * std::exp(24.f * (glm::dot(fill, ray) - 1.f));
            for (const float value : {rgb.r, rgb.g, rgb.b, 1.f}) {
                pixels.push_back(glm::packHalf1x16(value));
            }
        }
    }
    return Texture::FromRgba16f(kSize, std::move(pixels));
}

/**
 * @brief Share the unfiltered HDR source across capture and independent reference export.
 * @param finish Test scene variant.
 * @return The studio panorama, or null for scenes without a world graph.
 * @throws std::invalid_argument If the studio texture cannot be created.
 */
std::shared_ptr<const Texture> WorldSource(Finish finish) {
    if (finish != Finish::WORLD) {
        return {};
    }
    static const auto panorama = StudioPanorama();
    return panorama;
}

/**
 * @brief Share one oriented field between pigment, roughness and glow.
 * @param index Left thermal source, middle wavelength pattern or right two-color weave.
 * @return Snapshot containing the exact program exported to both Blender engines.
 * @throws std::domain_error When a requested material cannot be lowered.
 */
MeshMaterial SpectralSphere(unsigned index) {
    /*
     * Explicit UVs remove the host's implicit generated coordinate convention.
     */
    ShaderGraph graph;
    graph.SetBakeSize({512, 256});
    const auto uv    = graph.Uv();
    const auto field = index == 1 ? graph.Gabor3D(uv, {0.8f, 0.4f, -0.2f}, 6.f, 1.5f, 0.5f)
                                  : graph.Gabor(7.f, 1.45f, 0.68f, 0.47f);
    if (index != 1) {
        graph.Connect(uv.first, uv.second, field.first, "vector");
    }
    const auto rough = graph.Remap(field, 0.16f, 0.78f);
    if (index == 2) {
        const auto dye = graph.Mix(
            graph.Wavelength(459.f),
            graph.Blackbody(3600.f),
            graph.Remap(graph.Output(field, "intensity"), 0.f, 0.92f));
        return graph.Principled(dye, rough, 0.48f);
    }

    /*
     * Keep the thermal texture in HDR through emission. The wavelength
     * material spans blue, green and red across a single oriented field.
     */
    const auto tint    = index == 0 ? graph.Blackbody(graph.Remap(field, 850.f, 4850.f))
                                    : graph.Wavelength(graph.Remap(field, 385.f, 675.f));
    const auto surface = graph.Add(
        NodeKind::PRINCIPLED,
        {
            {"baseColor",
             graph.Mix(Color{0.012f, 0.018f, 0.032f}, tint, index == 0 ? 0.13f : 0.86f)},
            {"roughness", rough},
            {"emissionColor", tint},
            {"emissionStrength", index == 0 ? 0.16f : 0.25f}
    });
    return graph.Compile(surface);
}

/**
 * @brief Sample edges, a rounded radial pattern and smooth 3D cells on the same UV mesh.
 * @param index Sphere position from left to right.
 * @return Compiled material retaining the editable graph's connections for Blender export.
 * @throws std::domain_error When a requested texture cannot be evaluated.
 */
MeshMaterial CellularSphere(unsigned index) {
    /*
     * Explicit UVs ensure all engines use the same domain. The center sphere
     * reuses the sector coordinates in a second procedural operation.
     */
    ShaderGraph graph;
    graph.SetBakeSize({512, 256});
    const auto domain = index == 1 ? graph.RadialTiling(7.5f, 0.36f, true) : graph.Uv();
    const auto field  = graph.Voronoi(index == 1 ? 3.f : 9.f, 0.85f, domain);
    graph.Set(field, "dimensions", index == 2 ? "3D" : "2D");
    if (index == 0) {
        graph.Set(field, "feature", "DISTANCE_TO_EDGE");
        const auto glaze = graph.Ramp(
            field,
            {
                {   0.f,    {0.64f, 0.36f, 0.14f}},
                {0.025f,    {0.89f, 0.64f, 0.25f}},
                { 0.05f, {0.006f, 0.027f, 0.054f}},
                { 0.26f,   {0.014f, 0.27f, 0.34f}}
        });
        return graph.Principled(glaze, graph.Remap(field, 0.16f, 0.6f), 0.35f);
    }
    if (index == 1) {
        const auto pigment = graph.Ramp(
            field,
            {
                {  0.f,   {0.88f, 0.49f, 0.22f}},
                {0.36f,  {0.73f, 0.12f, 0.035f}},
                {0.57f, {0.21f, 0.019f, 0.027f}},
                {0.63f,   {0.95f, 0.74f, 0.48f}},
                {0.79f, {0.29f, 0.034f, 0.026f}}
        });
        return graph.Principled(pigment, 0.35f, 0.13f);
    }

    /*
     * A single 3D query feeds both the multiscale site color and distance.
     */
    graph.Set(field, "feature", "SMOOTH_F1");
    graph.Set(field, "smoothness", 0.52f);
    graph.Set(field, "detail", 1.35f);
    graph.Set(field, "normalize", true);
    const auto glaze =
        graph.Mix(Color{0.025f, 0.016f, 0.095f}, graph.Output(field, "color"), field);
    return graph.Principled(glaze, graph.Remap(field, 0.15f, 0.65f), 0.44f);
}

/**
 * @brief Build three different surface finishes using the same gradient engine.
 * @param index Ridged malachite, multiscale amber or a warped four-dimensional cloud.
 * @return Snapshot with the original graph retained for reference rendering.
 * @throws std::domain_error For an unsupported material input.
 */
MeshMaterial FractalSphere(unsigned index) {
    /*
     * Explicit coordinates make the host and local projection identical.
     * The middle sphere uses two coupled fields to vary its spatial scale.
     */
    ShaderGraph graph;
    graph.SetBakeSize({512, 256});
    if (index == 0) {
        const auto veins = graph.Noise(7.f, 3.5f);
        graph.Set(veins, "fractal", "RIDGED_MULTIFRACTAL");
        graph.Set(veins, "dimensions", "2D");
        graph.Set(veins, "offset", 0.78f);
        graph.Set(veins, "gain", 1.55f);
        graph.Set(veins, "distortion", 0.35f);
        const auto glaze = graph.Ramp(
            veins,
            {
                {  0.f, {0.008f, 0.012f, 0.023f}},
                {0.22f,   {0.025f, 0.36f, 0.23f}},
                {0.33f, {0.003f, 0.037f, 0.028f}},
                {0.48f,   {0.017f, 0.18f, 0.12f}},
                {0.64f,  {0.02f, 0.036f, 0.028f}},
                {0.76f,    {0.75f, 0.94f, 0.73f}},
                {0.84f, {0.016f, 0.047f, 0.036f}}
        });
        return graph.Principled(glaze, 0.27f, 0.24f);
    }
    if (index == 1) {
        const auto terrain = graph.Noise(2.8f, 1.45f);
        graph.Set(terrain, "fractal", "HETERO_TERRAIN");
        graph.Set(terrain, "offset", 0.56f);
        const auto bands = graph.Noise(graph.Remap(terrain, 3.f, 6.f), 3.1f);
        graph.Set(bands, "fractal", "MULTIFRACTAL");
        const auto contrast = graph.Remap(bands, 0.f, 1.f);
        graph.Set(contrast, "fromMax", 2.f);
        const auto gold = graph.Ramp(
            contrast,
            {
                { 0.08f, {0.045f, 0.005f, 0.002f}},
                {0.375f,  {0.38f, 0.057f, 0.015f}},
                { 0.51f,    {0.95f, 0.43f, 0.09f}},
                {  0.6f,  {0.15f, 0.019f, 0.003f}},
                { 0.95f,     {0.71f, 0.3f, 0.07f}}
        });
        return graph.Principled(gold, 0.32f, 0.46f);
    }

    /*
     * One four-dimensional warped signal drives both a color ramp and
     * surface roughness. No filtered image is supplied to the reference.
     */
    const auto cloud = graph.Noise4D(0.19f, 5.1f, 3.5f);
    graph.Set(cloud, "fractal", "HYBRID_MULTIFRACTAL");
    graph.Set(cloud, "offset", 0.45f);
    graph.Set(cloud, "gain", 1.35f);
    graph.Set(cloud, "distortion", 0.67f);
    const auto sky = graph.Ramp(
        cloud,
        {
            {  0.f, {0.015f, 0.002f, 0.04f}},
            {0.42f, {0.025f, 0.073f, 0.38f}},
            {0.78f,   {0.23f, 0.36f, 0.78f}},
            {  1.f,      {0.88f, 0.9f, 1.f}}
    });
    return graph.Principled(sky, graph.Remap(cloud, 0.18f, 0.7f), 0.12f);
}

/**
 * @brief Build a neutral ground plane and three colored spheres with different roughness.
 * @param scene New scene used for every timing sample.
 * @param finish Material program to use on each sphere.
 * @return Ground plane receiving the sphere shadows.
 */
std::shared_ptr<Mesh> Populate(Scene& scene, Finish finish) {
    scene.background_ = Color{0.035f, 0.045f, 0.07f, 1};
    const auto sun =
        scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, finish == Finish::WORLD ? 1.25f : 3.f);
    sun->cast_shadow_ = true;
    sun->position_.Set(-3, 5, 2);
    ShaderGraph graph;
    if (const auto panorama = WorldSource(finish)) {
        const auto sky     = graph.Background(graph.EnvironmentTexture(panorama), kWorldStrength);
        scene.environment_ = scene.background_environment_ = sky;
    }
    const auto bsdf = graph.Add(NodeKind::PRINCIPLED);
    graph.SetSurface(bsdf);
    graph.Set(bsdf, "baseColor", Color{0.5f, 0.5f, 0.5f});
    const auto floor =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(16, 16), graph.Compile());
    floor->receive_shadow_ = true;
    floor->rotation_.x_    = -std::numbers::pi_v<float> / 2;

    /*
     * Share tessellation, while changing both the material and world placement per object.
     */
    const auto                     sphere = std::make_shared<SphereGeometry>(0.8f, 48, 32);
    constexpr std::array<Color, 3> kTints{
        Color{ 0.6f, 0.06f, 0.03f},
        Color{0.04f, 0.45f, 0.12f},
        Color{ 0.1f,  0.2f,  0.7f}
    };
    for (unsigned i = 0; i < kTints.size(); ++i) {
        graph.Set(bsdf, "baseColor", kTints[i]);
        graph.Set(bsdf, "roughness", 0.25f + 0.25f * i);
        if (finish == Finish::WORLD) {
            graph.Set(bsdf, "metalness", 1.f - 0.5f * i);
        }
        const auto mesh = scene.CreateChild<Mesh>(
            sphere,
            finish == Finish::FRACTAL    ? FractalSphere(i)
            : finish == Finish::CELLULAR ? CellularSphere(i)
            : finish == Finish::SPECTRAL ? SpectralSphere(i)
            : finish == Finish::STRIPED  ? Striped(kTints[i])
                                         : graph.Compile());
        mesh->cast_shadow_ = mesh->receive_shadow_ = true;
        mesh->position_.Set(1.9f * (float(i) - 1), 0.8f, i == 1 ? 0.5f : 0.f);
    }
    return floor;
}

/**
 * @brief Attach the same UV noise program to still and animated ground materials.
 * @param graph Editable graph retaining both the coordinate and noise nodes.
 * @return Noise node with independent value and color outputs.
 * @throws std::invalid_argument If the catalog rejects the authored inputs.
 */
ShaderNodeId GroundNoise(ShaderGraph& graph) {
    const auto uv    = graph.Add(NodeKind::UV_MAP);
    const auto noise = graph.Add(
        NodeKind::NOISE,
        {
            {    "vector", ShaderLink{uv, "uv"}},
            {     "scale",                  6.f},
            {    "detail",                 3.5f},
            { "roughness",                0.65f},
            {"distortion",                 0.2f}
    });
    return noise;
}

/**
 * @brief Illuminate the floor through a spatial Light Falloff strength.
 * @param graph Owner of the reusable material inputs.
 * @param surface Principled floor receiving the distance-dependent emission.
 * @param noise Shared UV noise field.
 * @return Editable falloff output for subsequent smoothing changes.
 * @throws std::invalid_argument For incompatible sockets.
 * @throws std::out_of_range For a stale node handle.
 */
ShaderLink FloorFalloff(ShaderGraph& graph, ShaderNodeId surface, ShaderNodeId noise) {
    graph.SetBakeSize({512, 512});
    const auto gain  = graph.Remap(ShaderLink{noise, "value"}, 0.015f, 0.16f);
    const auto law   = graph.LightFalloff(gain, 6.f);
    const auto power = graph.Output(law, "linear");
    graph.Set(surface, "emissionColor", Color{0.14f, 0.46f, 0.8f});
    graph.Connect(power.first, power.second, surface, "emissionStrength");
    return power;
}

/**
 * @brief Measure moving-camera frames with synchronous readback and export the final view.
 * @param root Private reference job directory.
 * @param backend Native device required for every frame.
 * @param finish Use spatially varying materials.
 * @param angle Optional ANGLE provider path.
 * @param angular Animate an additional Layer Weight color blend.
 * @param program Connect Fresnel and a shared quadratic branch to the color blend.
 * @param bump Vary the world-space height of a shared noise field.
 * @throws std::runtime_error For a switched adapter, frozen frames or missing pixels.
 */
void MeasureRealtime(
    const std::filesystem::path& root,
    Backend                      backend,
    Finish                       finish,
    const std::filesystem::path& angle,
    bool                         angular,
    bool                         program,
    bool                         bump) {
    constexpr int      kWidth = 1280, kHeight = 720;
    constexpr unsigned kWarmup = 12, kFrames = 120;
    const auto         construction = Clock::now();
    Scene              scene;
    const auto         ground = Populate(scene, finish);
    ShaderGraph        graph;
    const bool         animateNoise = finish == Finish::FRACTAL;
    const auto         noise        = GroundNoise(graph);
    if (animateNoise) {
        /*
         * Keep the procedural update inside the timed loop. Publishing a new
         * time coordinate must replace the texture, leaving its PSO intact.
         */
        graph.SetBakeSize({64, 64});
        graph.Set(noise, "dimensions", "4D");
        graph.Set(noise, "detail", 1.25f);
        graph.Set(noise, "w", 0.25f);
    }
    const auto surface = graph.Add(
        NodeKind::PRINCIPLED,
        {
            {"specularTint", ShaderLink{noise, "color"}}
    });
    graph.SetSurface(surface);
    graph.Set(surface, "baseColor", Color{0.5f, 0.5f, 0.5f});

    /*
     * The angular workload uses the same scene, camera and UV noise. Its tint
     * also varies across the floor through an unbaked Layer Weight expression.
     */
    ShaderLink facing;
    if (angular) {
        facing = graph.Facing();
        const auto factor =
            program ? graph.Sum(graph.Multiply(facing, facing), graph.Fresnel()) : facing;
        const auto tint = graph.Mix({0.5f, 0.5f, 0.5f}, {0.06f, 0.19f, 0.42f}, factor);
        graph.Connect(tint.first, tint.second, surface, "baseColor");
    }

    /*
     * Keep the noise subgraph shared between tint and relief.
     */
    ShaderLink relief;
    if (bump) {
        relief = graph.Bump(ShaderLink{noise, "value"}, 0.08f);
        graph.Connect(relief.first, relief.second, surface, "normal");
    }
    ShaderLink falloff;
    if (finish == Finish::FALLOFF) {
        falloff = FloorFalloff(graph, surface, noise);
    } else if (finish == Finish::PHOTOMETRY) {
        ProjectPhotometry(graph, surface);
    }
    ground->SetMaterial(graph.Compile());
    const auto projection = ground->GetMaterial().Standard()->emissive_map_;
    if ((finish == Finish::PHOTOMETRY || finish == Finish::FALLOFF) &&
        (!projection || !projection->IsRgba16f())) {
        throw std::runtime_error("Missing floating-point radiance texture");
    }
    const auto slopes = ground->GetMaterial().Standard()->normal_map_;
    if (bump && !slopes) {
        throw std::runtime_error("Missing height derivatives");
    }
    auto map = ground->GetMaterial().Standard()->specular_color_map_;
    if (!map) {
        throw std::runtime_error("Missing noise texture");
    }
    scene.SetHighQualityRendering(true);
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 1024;
    scene.SetSsaa({.samples_ = 1});
    RealtimeRenderer renderer{
        kWidth, kHeight, {.backend_ = backend, .angle_library_directory_ = angle}
    };
    PerspectiveCamera camera{40, float(kWidth) / kHeight};

    /*
     * Warm one real offscreen frame during loading, with the final feature set.
     * Submission time and the subsequent synchronous frame are reported separately.
     */
    camera.position_.Set(1.5f, 2.8f, 6);
    camera.LookAt(0, 0.8f, 0);
    const auto loading = Clock::now();
    const auto setup   = std::chrono::duration<double, std::milli>(loading - construction).count();
    renderer.Compile(scene, camera);
    const auto prepare  = std::chrono::duration<double, std::milli>(Clock::now() - loading).count();
    const auto prepared = renderer.ForwardPipelineBuildCount();
    std::array<double, kFrames> times{};
    Image                       finalImage;
    std::vector<std::uint8_t>   first;
    double                      coldFrame    = 0;
    std::uint64_t               warmedBuilds = 0;
    std::array<double, kFrames> updates{};

    /*
     * Include the application camera update, draw preparation, GPU work and CPU readback.
     * The orbit ends at the exact camera exported to EEVEE. No two adjacent views coincide.
     */
    for (unsigned i = 0; i < kWarmup + kFrames; ++i) {
        const auto start    = Clock::now();
        const auto rotation = 0.006f * (float(i) - float(kWarmup + kFrames - 1));

        /*
         * Exercise graph publication as well as camera motion. These are uniform
         * edits and must not affect the set of required forward pipeline variants.
         */
        const float shift = 0.2f * std::sin(5.f * rotation);
        if (angular) {
            graph.Set(facing, "blend", 0.5f + shift);
        } else {
            graph.Set(surface, "baseColor", Color{0.5f + shift, 0.5f, 0.5f - shift});
        }
        if (bump) {
            graph.Set(relief, "distance", 0.08f + shift * 0.2f);
            graph.Set(relief, "strength", 0.7f - shift);
        }
        if (animateNoise) {
            graph.Set(noise, "w", 0.25f + 0.004f * float(i + 1));
        }
        if (finish == Finish::FALLOFF) {
            graph.Set(falloff, "smooth", 6.f + 20.f * shift);
            graph.Set(surface, "emissionColor", Color{0.14f, 0.46f + shift, 0.8f - shift});
        } else if (projection) {
            const float intensity = 0.16f + 0.6f * shift;
            graph.Set(
                surface, "emissionColor", Color{intensity, 0.42f * intensity, 0.12f * intensity});
        }
        graph.Set(surface, "roughness", 0.5f + shift);
        ground->SetMaterial(graph.Compile());
        if (projection != ground->GetMaterial().Standard()->emissive_map_) {
            throw std::runtime_error("Uniform gain rebuilt the radiance texture");
        }
        if (finish == Finish::FALLOFF &&
            ground->GetMaterial().ForwardGraph()->Standard()->emissive_map_ != projection) {
            throw std::runtime_error("Forward and traced falloff maps diverged");
        }
        const auto& current = ground->GetMaterial().Standard()->specular_color_map_;
        if (!current || (current != map) != animateNoise) {
            throw std::runtime_error("Invalid texture reuse during graph animation");
        }
        map = current;
        if (ground->GetMaterial().Standard()->normal_map_ != slopes) {
            throw std::runtime_error("Bump animation replaced the cached slopes");
        }
        const auto updated = Clock::now();
        const auto x       = 1.5f * std::cos(rotation) + 6 * std::sin(rotation);
        const auto z       = 6 * std::cos(rotation) - 1.5f * std::sin(rotation);
        camera.position_.Set(x, 2.8f, z);
        camera.LookAt(0, 0.8f, 0);
        finalImage = renderer.RenderToImage(scene, camera);
        const auto elapsed =
            std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (renderer.GetBackend() != backend || finalImage.pixels_.size() != kWidth * kHeight * 4) {
            throw std::runtime_error("Missing realtime frame");
        }
        if (i == 0) {
            coldFrame = elapsed;
        }
        if (i + 1 == kWarmup) {
            warmedBuilds = renderer.ForwardPipelineBuildCount();
        }
        if (i == kWarmup) {
            first = finalImage.pixels_;
        }
        if (i >= kWarmup) {
            times[i - kWarmup] = elapsed;
            updates[i - kWarmup] =
                std::chrono::duration<double, std::micro>(updated - start).count();
        }
    }
    if (first == finalImage.pixels_) {
        throw std::runtime_error("Camera motion did not reach the framebuffer");
    }
    const auto total        = std::accumulate(times.begin(), times.end(), 0.);
    const auto frameHistory = times;
    const auto rebuilds     = renderer.ForwardPipelineBuildCount() - warmedBuilds;
    std::ranges::sort(times);
    std::ranges::sort(updates);
    const auto fps    = 1000 * kFrames / total;
    const auto median = 0.5 * (times[kFrames / 2] + times[kFrames / 2 - 1]);
    const auto p95    = times[95 * kFrames / 100 - 1];
    const auto missed =
        std::ranges::count_if(times, [](double duration) { return duration > 1000. / 60; });
    std::cout << "Realtime " << renderer.GetDriverName() << " " << kWidth << "x" << kHeight
              << " frames " << kFrames << " fps " << fps << " median_ms " << median << " p95_ms "
              << p95 << " over_16.67_ms " << missed << " worst_ms " << times.back() << " setup_ms "
              << setup << " prepare_ms " << prepare << " first_ms " << coldFrame << " prepared "
              << prepared << " forward_warm " << warmedBuilds << " builds_after_warm " << rebuilds
              << " graph_p95_us " << updates[95 * kFrames / 100 - 1] << '\n';
    std::ofstream timing(root / "timing.json");
    timing.exceptions(std::ios::failbit | std::ios::badbit);
    timing << nlohmann::json{
        {        "falloff",           finish == Finish::FALLOFF},
        {            "ies",        finish == Finish::PHOTOMETRY},
        {          "world",             finish == Finish::WORLD},
        {        "fractal",                        animateNoise},
        {       "cellular",          finish == Finish::CELLULAR},
        {       "spectral",          finish == Finish::SPECTRAL},
        {           "bump",                                bump},
        {        "angular",                             angular},
        {        "program",                             program},
        {          "setup",                               setup},
        {        "prepare",                             prepare},
        {       "prepared",                            prepared},
        {            "fps",                                 fps},
        {         "median",                              median},
        {            "p95",                                 p95},
        {            "max",                        times.back()},
        {          "first",                           coldFrame},
        {         "frames",                             kFrames},
        {         "missed",                              missed},
        {        "history",                        frameHistory},
        {         "warmup",                             kWarmup},
        {  "forwardBuilds",                        warmedBuilds},
        {"forwardRebuilds",                            rebuilds},
        {       "resident", renderer.ForwardPipelineCacheSize()},
        {     "graphP95Us",     updates[95 * kFrames / 100 - 1]},
        {         "driver",            renderer.GetDriverName()}
    };
    timing.close();
    if (!warmedBuilds || rebuilds) {
        throw std::runtime_error("Unexpected forward pipeline creation during uniform animation");
    }

    /*
     * Reference export and conversion to float are outside the measured region.
     */
    TraceOptions options;
    options.size_              = {kWidth, kHeight};
    options.samples_per_pixel_ = 1;
    auto snapshot              = Detail::CaptureTraceScene(scene, camera, options);
    Detail::PrepareTraceGeometry(snapshot, {});
    Detail::WritePacket(root, snapshot, options, WorldSource(finish).get(), kWorldStrength);
    std::vector<float> values;
    values.reserve(finalImage.pixels_.size());
    for (auto byte : finalImage.pixels_) {
        values.push_back(byte / 255.f);
    }
    std::ofstream pixels(root / "native.bin", std::ios::binary);
    pixels.exceptions(std::ios::failbit | std::ios::badbit);
    pixels.write(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(float));
}

/**
 * @brief Render one warmup frame and five measured frames with native scene capture.
 * @param root Private directory for the comparison packet and linear reference.
 * @param backend Explicit native device matching the host comparison.
 * @param raster Explicit offscreen backend for EEVEE, or AUTOMATIC to run the trace benchmark.
 * @param finish Use the graph with spatially varying color and roughness.
 * @param bump Give the ground the same UV noise relief as the live benchmark.
 * @throws std::exception If a render fails or produces a different sample budget.
 */
void MeasureFrame(
    const std::filesystem::path& root,
    TraceBackend                 backend,
    Backend                      raster,
    Finish                       finish,
    bool                         bump) {
    Scene      scene;
    const auto floor = Populate(scene, finish);
    if (finish == Finish::PHOTOMETRY || finish == Finish::FALLOFF) {
        ShaderGraph graph;
        const auto  surface = graph.Add(NodeKind::PRINCIPLED);
        graph.SetSurface(surface);
        graph.Set(surface, "baseColor", Color{0.5f, 0.5f, 0.5f});
        if (finish == Finish::FALLOFF) {
            FloorFalloff(graph, surface, GroundNoise(graph));
        } else {
            ProjectPhotometry(graph, surface);
        }
        floor->SetMaterial(graph.Compile());
    }
    if (bump) {
        ShaderGraph graph;
        const auto  normal = graph.Bump(ShaderLink{GroundNoise(graph), "value"}, 0.08f, 0.7f);
        floor->SetMaterial(graph.Principled(0.5f, 0.5f, 0.f, normal));
    }

    auto camera = MakePerspectiveCamera(40, 1.6f);
    camera.position_.Set(1.5f, 2.8f, 6);
    camera.LookAt(0, 0.8f, 0);
    Renderer renderer;
    renderer.SetSize(512, 320);
    renderer.SetSampling(16, 4);
    renderer.options_.backend_ = backend;

    /*
     * Export the exact triangle streams and camera once, outside all timed runs.
     */
    auto snapshot = Detail::CaptureTraceScene(scene, camera, renderer.options_);
    Detail::PrepareTraceGeometry(snapshot, {});
    Detail::WritePacket(
        root, snapshot, renderer.options_, WorldSource(finish).get(), kWorldStrength);
    if (raster != Backend::AUTOMATIC) {
        scene.SetHighQualityRendering(true);
        scene.SetSsaa({.samples_ = 16, .unbiased_ = false});
        scene.shadows_enabled_ = true;
        scene.shadow_map_size_ = 2048;
        RealtimeRenderer realtime{512, 320, {.backend_ = raster}};
        const auto       frame = realtime.RenderToImage(scene, camera);
        if (frame.pixels_.size() != 512 * 320 * 4 || realtime.GetBackend() != raster) {
            throw std::runtime_error("Missing requested raster output");
        }
        std::cout << "Offscreen " << realtime.GetDriverName() << '\n';
        std::vector<float> values;
        values.reserve(frame.pixels_.size());
        for (auto channel : frame.pixels_) {
            values.push_back(channel / 255.f);
        }
        std::ofstream pixels;
        pixels.exceptions(std::ios::failbit | std::ios::badbit);
        pixels.open(root / "native.bin", std::ios::binary);
        pixels.write(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(float));
        return;
    }
    std::array<double, 5> times{};
    for (unsigned i = 0; i <= times.size(); ++i) {
        const auto start   = Clock::now();
        const auto frame   = renderer.Render(scene, camera);
        const auto elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        if (!frame || frame.backend_ != backend || frame.sampling_.paths_ != 512 * 320 * 16) {
            throw std::runtime_error("Frame failed or sample budget changed: " + frame.error_);
        }
        if (!i) {
            std::cout << frame.device_->name_ << " warmup s " << elapsed << '\n';
        } else {
            times[i - 1] = elapsed;
        }
        if (i == times.size()) {
            std::ofstream pixels;
            pixels.exceptions(std::ios::failbit | std::ios::badbit);
            pixels.open(root / "native.bin", std::ios::binary);
            pixels.write(
                reinterpret_cast<const char*>(frame.linear_pixels_.data()),
                frame.linear_pixels_.size() * sizeof(Color));
        }
    }
    std::ranges::sort(times);
    const auto median = times[times.size() / 2];
    std::cout << "Native median s " << median << " range " << times.front() << " - " << times.back()
              << '\n';
    std::ofstream(root / "native.txt") << median;
}

}

/**
 * @brief Run in a disposable directory created by the benchmark harness.
 * @param argc Argument count.
 * @param argv Output directory, device and optional scene material variant.
 * @return Zero on completion, nonzero for unsupported devices or test failures.
 */
int main(int argc, char** argv) {
    using namespace XOS::Nerion;
    try {
        Test::MeasureGraph();
        if (argc == 1) {
            return 0;
        }
        if (argc >= 4 &&
            (std::string_view{argv[2]} == "LIVE" || std::string_view{argv[2]} == "LIVE_ANGULAR" ||
             std::string_view{argv[2]} == "LIVE_PROGRAM" ||
             std::string_view{argv[2]} == "LIVE_BUMP" || std::string_view{argv[2]} == "LIVE_IES" ||
             std::string_view{argv[2]} == "LIVE_FALLOFF" ||
             std::string_view{argv[2]} == "LIVE_WORLD" ||
             std::string_view{argv[2]} == "LIVE_FRACTAL" ||
             std::string_view{argv[2]} == "LIVE_CELLULAR" ||
             std::string_view{argv[2]} == "LIVE_SPECTRAL")) {
            const std::string_view device{argv[3]};
            const auto             backend = device == "metal"    ? Backend::METAL
                                             : device == "vulkan" ? Backend::VULKAN
                                             : device == "gles"   ? Backend::GLES
                                             : device == "dx12"
                                                 ? Backend::D3D12
                                                 : throw std::invalid_argument("Unknown raster device");
            Test::MeasureRealtime(
                argv[1],
                backend,
                std::string_view{argv[2]} == "LIVE_FALLOFF"    ? Test::Finish::FALLOFF
                : std::string_view{argv[2]} == "LIVE_IES"      ? Test::Finish::PHOTOMETRY
                : std::string_view{argv[2]} == "LIVE_WORLD"    ? Test::Finish::WORLD
                : std::string_view{argv[2]} == "LIVE_FRACTAL"  ? Test::Finish::FRACTAL
                : std::string_view{argv[2]} == "LIVE_CELLULAR" ? Test::Finish::CELLULAR
                : std::string_view{argv[2]} == "LIVE_SPECTRAL" ? Test::Finish::SPECTRAL
                                                               : Test::Finish::STRIPED,
                argc > 4 ? argv[4] : "",
                std::string_view{argv[2]} == "LIVE_ANGULAR" ||
                    std::string_view{argv[2]} == "LIVE_PROGRAM",
                std::string_view{argv[2]} == "LIVE_PROGRAM",
                std::string_view{argv[2]} == "LIVE_BUMP");
            return 0;
        }
        const std::string_view variant = argc == 4 ? argv[3] : "";
        if (argc != 3 && !(argc == 4 && (variant == "--procedural" || variant == "--spectral" ||
                                         variant == "--falloff" || variant == "--ies" ||
                                         variant == "--world" || variant == "--fractal" ||
                                         variant == "--cellular" || variant == "--bump"))) {
            throw std::invalid_argument("Expected a directory and device");
        }
        const std::string_view kind{argv[2]};
        const auto             raster = kind == "RASTER"          ? Backend::METAL
                                        : kind == "RASTER_VULKAN" ? Backend::VULKAN
                                                                  : Backend::AUTOMATIC;
        const auto backend = (kind == "CPU" || raster != Backend::AUTOMATIC) ? TraceBackend::CPU
                             : kind == "VULKAN"   ? TraceBackend::VULKAN_COMPUTE
                             : kind == "VULKANRT" ? TraceBackend::VULKAN_RAY_TRACING
                             : kind == "METAL"    ? TraceBackend::METAL_COMPUTE
                             : kind == "METALRT"  ? TraceBackend::METAL_RAY_TRACING
                             : kind == "CUDA"
                                 ? TraceBackend::CUDA
                                 : throw std::invalid_argument("Unknown benchmark device");
        const auto finish  = variant == "--falloff"    ? Test::Finish::FALLOFF
                             : variant == "--ies"      ? Test::Finish::PHOTOMETRY
                             : variant == "--world"    ? Test::Finish::WORLD
                             : variant == "--fractal"  ? Test::Finish::FRACTAL
                             : variant == "--cellular" ? Test::Finish::CELLULAR
                             : variant == "--spectral" ? Test::Finish::SPECTRAL
                             : argc == 4               ? Test::Finish::STRIPED
                                                       : Test::Finish::SOLID;
        Test::MeasureFrame(argv[1], backend, raster, finish, variant == "--bump");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

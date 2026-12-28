/**
 * @file texture-gallery.cc
 * @brief Render ten UV-driven Principled materials under a common studio lighting rig.
 */

#include "texture-gallery.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Each square tile covers two world units in the orthographic camera.
 */
constexpr int kTile = 256, kWidth = 5 * kTile, kHeight = 2 * kTile;

/**
 * @brief Locate the original JPEG from the source tree or an enclosing repository directory.
 * @return Decoded sRGB photograph shared by the sampler and the exported graph.
 * @throws std::runtime_error If the fixture is absent or cannot be decoded.
 */
[[nodiscard]] std::shared_ptr<const Texture> Coast() {
    const auto photo = std::filesystem::path{"ui/samples/chat/assets/coast.jpg"};
    const auto local = std::filesystem::path{__FILE__}.parent_path().parent_path() / photo;
    if (std::filesystem::is_regular_file(local)) {
        return Texture::Load(local);
    }

    /*
     * Relative compiler paths also occur when the executable is launched
     * below the project root, for example from a build directory.
     */
    auto folder = std::filesystem::current_path();
    while (folder != folder.root_path()) {
        const auto candidate = folder / "benchmark" / photo;
        if (std::filesystem::is_regular_file(candidate)) {
            return Texture::Load(candidate);
        }
        folder = folder.parent_path();
    }
    throw std::runtime_error("Texture gallery requires benchmark/ui/samples/chat/assets/coast.jpg");
}

/**
 * @brief Convert a scalar texture into a scene-linear palette in the original node graph.
 * @param graph Pool receiving the color ramp and its link.
 * @param source Scalar pattern to colorize.
 * @param stops Ordered color stops, copied during publication.
 * @return Linked color output.
 * @throws std::exception On an invalid socket or palette.
 */
[[nodiscard]] ShaderLink
Palette(ShaderGraph& graph, const ShaderLink& source, const std::array<RampStop, 4>& stops) {
    const auto ramp = graph.Add(
        NodeKind::COLOR_RAMP,
        {
            {"factor", source}
    });
    graph.SetRamp(ramp, stops);
    return graph.Output(ramp, "color");
}

/**
 * @brief Publish one material from an independent, short-lived node pool.
 * @param panel Row-major sphere index in the five-column gallery.
 * @param roughness Share the pigment signal with a diffuse roughness expression.
 * @return Immutable Principled surface retaining the source graph for the reference.
 * @throws std::exception On an unsupported expression, invalid panel or missing image.
 */
[[nodiscard]] MeshMaterial Swatch(unsigned panel, bool roughness) {
    ShaderGraph graph;
    graph.SetBakeSize({1024, 512});
    /*
     * Keep the original lighting, tint and specular width for a paired
     * comparison. Only the path variant consumes this extra connection.
     */
    const auto surface = [&](const ShaderLink& color, float width, float metal = 0.f) {
        const auto node = graph.PrincipledNode(color, width, metal);
        if (roughness) {
            const auto channel = graph.SplitRgb(color)[panel % 3];
            const auto matte   = graph.Math("MULTIPLY_ADD", channel, 1.25f, 0.0625f);
            graph.Connect(matte, node, "diffuseRoughness");
        }
        return graph.Compile(node);
    };

    /*
     * The visible hemisphere spans U from zero through one half. A 2:1
     * scale makes a tile square near the equator. Keep the photograph
     * on its own chart to preserve its panoramic aspect ratio.
     */
    const auto uv = graph.Uv();
    if (panel == 9) {
        const auto coast = graph.Mapping(uv, glm::vec3{0.08f, 0, 0}, 0.f, glm::vec3{0.9f, 1, 1});
        return surface(graph.ImageTexture(Coast(), coast), 0.49f);
    }
    const auto chart = graph.Mapping(uv, 0.f, 0.f, glm::vec3{2, 1, 1});
    switch (panel) {
    case 0: {
        /*
         * Fired clay and a dark grout line, with a staggered running bond.
         */
        const auto brick = graph.Add(
            NodeKind::BRICK,
            {
                {         "vector",                         chart},
                {         "colorA",   Color{0.88f, 0.24f, 0.067f}},
                {         "colorB",  Color{0.34f, 0.024f, 0.012f}},
                {         "mortar", Color{0.035f, 0.012f, 0.015f}},
                {          "scale",                         3.45f},
                {          "width",                          0.5f},
                {         "height",                        0.245f},
                {          "joint",                        0.016f},
                {     "smoothness",                         0.48f},
                {         "offset",                          0.5f},
                {"offsetFrequency",                             2}
        });
        return surface(graph.Output(brick, "color"), 0.48f);
    }
    case 1: {
        /*
         * Rotate the checkers in UV space so the equator crosses the tiles.
         */
        const auto rotated =
            graph.Mapping(chart, glm::vec3{0.12f, 0.07f, 0}, glm::vec3{0, 0, 0.49f});
        const auto enamel =
            graph.Checker({0.84f, 0.78f, 0.58f}, {0.012f, 0.046f, 0.13f}, 8.f, rotated);
        return surface(enamel, 0.32f, 0.08f);
    }
    case 2: {
        /*
         * Expand the dense central range of a directional Gabor field.
         */
        const auto gabor = graph.Gabor(7.4f, 1.36f, 0.71f, -0.66f);
        graph.Connect(chart, gabor, "vector");
        const auto contrast = graph.Math("MULTIPLY_ADD", gabor, 4.2f, -1.6f);
        const auto jade     = graph.Mix({0.002f, 0.031f, 0.047f}, {0.085f, 0.88f, 0.53f}, contrast);
        return surface(jade, 0.36f, 0.12f);
    }
    case 3: {
        /*
         * A diagonal sunset gradient gives a low-frequency lighting control.
         */
        const auto slope  = graph.Mapping(chart, glm::vec3{-0.16f, 0, 0}, glm::vec3{0, 0, -1.1f});
        const auto sunset = Palette(
            graph,
            graph.Gradient("EASING", slope),
            {
                RampStop{  0.f,     {1.f, 0.75f, 0.12f}},
                RampStop{0.37f,    {1.f, 0.17f, 0.064f}},
                RampStop{0.63f,  {0.65f, 0.016f, 0.19f}},
                RampStop{  1.f, {0.063f, 0.016f, 0.25f}}
        });
        return surface(sunset, 0.38f);
    }
    case 4: {
        const auto magic = graph.Add(
            NodeKind::MAGIC,
            {
                {    "vector", chart},
                {     "scale",  3.6f},
                {"distortion",  1.6f},
                {     "depth",     3}
        });
        return surface(graph.Output(magic, "color"), 0.41f, 0.09f);
    }
    case 5: {
        /*
         * Closely spaced stops reveal the finer octaves as icy veins.
         */
        const auto cloud = graph.Noise(5.f, 5.f, chart);
        graph.Set(cloud, "distortion", 0.48f);
        graph.SetProperty(cloud.first, "dimensions", "2D");
        const auto ice = Palette(
            graph,
            cloud,
            {
                RampStop{0.24f, {0.004f, 0.009f, 0.065f}},
                RampStop{0.46f,  {0.024f, 0.073f, 0.35f}},
                RampStop{0.56f,   {0.025f, 0.47f, 0.85f}},
                RampStop{0.69f,      {0.81f, 0.98f, 1.f}}
        });
        return surface(ice, 0.39f, 0.04f);
    }
    case 6: {
        const auto edge = graph.Voronoi(9.5f, 0.96f, chart);
        graph.SetProperty(edge.first, "dimensions", "2D");
        graph.SetProperty(edge.first, "feature", "DISTANCE_TO_EDGE");
        const auto stone = Palette(
            graph,
            edge,
            {
                RampStop{   0.f,       {1.f, 0.8f, 0.31f}},
                RampStop{0.034f,   {0.91f, 0.39f, 0.035f}},
                RampStop{0.049f, {0.018f, 0.006f, 0.035f}},
                RampStop{ 0.39f,   {0.17f, 0.036f, 0.21f}}
        });
        return surface(stone, 0.35f, 0.18f);
    }
    case 7: {
        /*
         * Distortion bends a single wave family into broad marbled bands.
         */
        const auto wave = graph.Add(
            NodeKind::WAVE,
            {
                {     "vector",   chart},
                {      "shape", "BANDS"},
                {       "axis",     "X"},
                {    "profile",   "SIN"},
                {      "scale",   2.68f},
                {      "phase",   0.34f},
                { "distortion",    5.6f},
                {     "detail",     3.f},
                {  "roughness",   0.56f},
                {"detailScale",   1.25f}
        });
        const auto ribbon =
            graph.Mix({0.64f, 0.025f, 0.013f}, {0.99f, 0.76f, 0.36f}, graph.Output(wave, "value"));
        return surface(ribbon, 0.37f);
    }
    case 8: {
        /*
         * Quantize before hashing. Every sample of a mosaic tile shares
         * its seed across the CPU texture bake and Blender evaluation.
         */
        const auto grid  = graph.VectorMath("FLOOR", graph.VectorMath("SCALE", chart, 24.f));
        const auto grain = graph.Add(
            NodeKind::WHITE_NOISE,
            {
                {    "vector", grid},
                {"dimensions", "2D"}
        });
        const auto mosaic = Palette(
            graph,
            graph.Output(grain, "value"),
            {
                RampStop{  0.f, {0.01f, 0.026f, 0.15f}},
                RampStop{0.48f, {0.012f, 0.32f, 0.38f}},
                RampStop{ 0.8f,  {0.13f, 0.85f, 0.65f}},
                RampStop{  1.f,  {0.98f, 0.81f, 0.14f}}
        });
        return surface(mosaic, 0.43f, 0.11f);
    }
    default: throw std::out_of_range("Unknown texture gallery material");
    }
}

/**
 * @brief Require complete linear pixels and measurable shading inside every silhouette.
 * @param pixel Accessor returning a linear color for a row-major pixel index.
 * @throws std::runtime_error On nonfinite radiance or a blank sphere.
 */
void Validate(const auto& pixel) {
    std::array<float, 10> low{}, high{};
    low.fill(1.f);
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const auto c = pixel(y * kWidth + x);
            if (!std::isfinite(c.r_) || !std::isfinite(c.g_) || !std::isfinite(c.b_) ||
                !std::isfinite(c.a_)) {
                throw std::runtime_error("Nonfinite texture gallery output");
            }

            /*
             * Restrict the range measurement to an interior disk. A
             * silhouette against the dark background cannot pass alone.
             */
            const int dx = x % kTile - kTile / 2, dy = y % kTile - kTile / 2;
            if (dx * dx + dy * dy < 96 * 96) {
                const int   panel = (y / kTile) * 5 + x / kTile;
                const float peak  = std::max({c.r_, c.g_, c.b_});
                low[panel]        = std::min(low[panel], peak);
                high[panel]       = std::max(high[panel], peak);
            }
        }
    }
    for (unsigned i = 0; i < high.size(); ++i) {
        if (high[i] - low[i] < 0.04f) {
            throw std::runtime_error("Blank texture gallery sphere " + std::to_string(i));
        }
    }
}

/**
 * @brief Capture raw linear RGBA8 without a display transfer function.
 * @param renderer Raster device configured at the full gallery resolution.
 * @param scene Ten immutable mesh materials under studio lights.
 * @param camera Fixed orthographic camera.
 * @param output Binary stream receiving the validated frame.
 * @throws std::exception For an incomplete image, failed render or failed write.
 */
void Preview(auto& renderer, Scene& scene, OrthographicCamera& camera, std::ofstream& output) {
    renderer.UseLinearOutput();
    const auto frame = renderer.RenderToImage(scene, camera);
    if (frame.size_.width_ != kWidth || frame.size_.height_ != kHeight ||
        frame.pixels_.size() != kWidth * kHeight * 4) {
        throw std::runtime_error("Incomplete texture gallery raster image");
    }
    Validate([&](int i) {
        const auto* p = frame.pixels_.data() + 4 * i;
        return Color{p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, p[3] / 255.f};
    });
    output.write(reinterpret_cast<const char*>(frame.pixels_.data()), frame.pixels_.size());
}

}

/**
 * @brief Export one unchanged scene to the native device and the reference packet.
 * @param directory Destination for scene metadata, source data and raw native pixels.
 * @param backend Raster device, automatic for paths or Dawn.
 * @param trace Requested path device, checked against the completed frame.
 * @param dawn Request native WebGPU rasterization.
 * @param angle Optional GLES implementation directory.
 * @param samples Requested path samples per pixel, replaced by one for raster captures.
 * @param roughness Connect the current pigment to each diffuse width input.
 * @throws std::exception On invalid input, unavailable backend, bad output or failed export.
 */
void WriteTextureGallery(
    const std::filesystem::path& directory,
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    unsigned                     samples,
    bool                         roughness) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetMsaaSamples(1);
    scene.SetSsaa({.samples_ = 1});
    scene.SetPostEffects({});
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    scene.background_ = Color{0.008f, 0.014f, 0.031f};
    OrthographicCamera camera{-5, 5, 2, -2};
    camera.position_.Set(0, 0, 5);

    /*
     * Use the same warm key, blue rim and soft lower fill for every
     * material. No screen-dependent effects can change the comparison.
     */
    const auto key  = scene.CreateChild<DirectionalLight>(Color{1.f, 0.9f, 0.78f}, 3.36f);
    const auto rim  = scene.CreateChild<DirectionalLight>(Color{0.32f, 0.63f, 1.f}, 3.45f);
    const auto fill = scene.CreateChild<DirectionalLight>(Color{0.65f, 0.78f, 1.f}, 0.82f);
    key->position_.Set(-0.72f, 0.88f, 1.24f);
    rim->position_.Set(1.15f, 0.62f, -0.56f);
    fill->position_.Set(0.3f, -0.5f, 0.83f);
    const auto sphere = std::make_shared<SphereGeometry>(0.86f, 128, 80);
    /*
     * Offset the columns in depth so neighboring spheres do not eclipse the
     * rim light. Their projected radius stays constant in this orthographic view.
     */
    for (unsigned i = 0; i < 10; ++i) {
        const auto  mesh   = scene.CreateChild<Mesh>(sphere, Swatch(i, roughness));
        const float column = float(i % 5) - 2.f;
        mesh->position_.Set(2.f * column, 1.f - 2.f * (i / 5), column);
    }

    /*
     * Retain unmodified source nodes for the independent reference renderer.
     * The path image uses four float channels, while raster uses four bytes.
     */
    std::filesystem::create_directories(directory);
    Renderer renderer;
    renderer.options_.backend_ = trace;
    renderer.SetSize(kWidth, kHeight);
    if (dawn || backend != Backend::AUTOMATIC) {
        samples = 1;
    }
    renderer.SetSampling(samples, 0);
    {
        auto capture = Detail::CaptureTraceScene(scene, camera, renderer.options_);
        Detail::PrepareTraceGeometry(capture, {});
        Detail::WritePacket(directory, capture, renderer.options_, nullptr, 1.f, &scene);
    }
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(directory / "native.bin", std::ios::binary);
    if (dawn) {
#if defined(NXR_RENDER_HAS_DAWN)
        WebGpuRenderer preview{kWidth, kHeight, 1};
        Preview(preview, scene, camera, output);
#else
        throw std::runtime_error("Native WebGPU disabled");
#endif
    } else if (backend != Backend::AUTOMATIC) {
        RealtimeRenderer preview{
            kWidth, kHeight, {.backend_ = backend, .angle_library_directory_ = angle}
        };
        if (preview.GetBackend() != backend) {
            throw std::runtime_error("Unexpected texture gallery raster backend");
        }
        Preview(preview, scene, camera, output);
    } else {
        const auto frame = renderer.Render(scene, camera);
        if (!frame || !frame.device_ || (trace != TraceBackend::AUTO && frame.backend_ != trace) ||
            frame.gpu_integration_ != (frame.backend_ != TraceBackend::CPU) || frame.denoised_ ||
            frame.linear_pixels_.size() != kWidth * kHeight ||
            frame.sampling_.paths_ != std::uint64_t{kWidth} * kHeight * samples) {
            throw std::runtime_error("Texture gallery integration failed " + frame.error_);
        }
        Validate([&](int i) { return frame.linear_pixels_[i]; });
        static_assert(sizeof(Color) == 4 * sizeof(float));
        output.write(
            reinterpret_cast<const char*>(frame.linear_pixels_.data()),
            frame.linear_pixels_.size() * sizeof(Color));
    }
    output.close();
}

}  // namespace XOS::Nerion::Test

/**
 * @file fiber-gallery.cc
 * @brief Render matched velvet and tapered fiber geometry under a three-light rig.
 */

#include "fiber-gallery.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"

#include <glm/geometric.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <numbers>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

constexpr int      kResolution = 768;
constexpr unsigned kPoints     = 6;
constexpr unsigned kSides      = 4;
constexpr unsigned kPerShade   = 3400;
constexpr float    kTurn       = 2.f * std::numbers::pi_v<float>;

/**
 * @brief Vary the fold phase across the cloth to break up straight ridges.
 * @param x Horizontal location on the cloth in world units.
 * @param y Vertical location on the cloth in world units.
 * @return Camera-facing depth of the undisturbed fabric.
 */
float Fold(float x, float y) noexcept {
    const float u     = x - 0.43f * y + 0.105f * std::sin(3.f * y + x);
    const float phase = 9.8f * u + 0.6f * std::cos(4.2f * u);
    return -1.02f + 0.105f * std::sin(phase) + 0.036f * std::sin(2.f * phase + 0.83f) +
           0.03f * std::cos(3.4f * y + 1.6f * x);
}

/**
 * @brief Shape the backing sheet and recalculate its smooth normals.
 * @param scene Studio scene receiving the velvet sphere and fabric.
 * @throws std::exception If a geometry or closure cannot be published.
 */
void Velvet(Scene& scene) {
    auto cloth = std::make_shared<PlaneGeometry>(5.f, 5.f, 320, 256);
    for (auto& vertex : cloth->EditVertices()) {
        const float     x    = vertex.position_.x_;
        const float     y    = vertex.position_.y_;
        constexpr float step = 0.001f;
        vertex.position_.z_  = Fold(x, y);
        vertex.normal_.Set(glm::normalize(glm::vec3{
            Fold(x - step, y) - Fold(x + step, y),
            Fold(x, y - step) - Fold(x, y + step),
            2.f * step}));
    }
    cloth->MarkNeedsUpdate();

    /*
     * The backing and sample use different fiber distributions. All
     * colors remain linear through the raw comparison and EXR export.
     */
    ShaderGraph graph;
    const auto  pile     = graph.SheenNode(Color{0.77f, 0.067f, 0.125f}, 0.4f, "ASHIKHMIN");
    const auto  dye      = graph.DiffuseNode(Color{0.245f, 0.004f, 0.021f}, 0.34f);
    const auto  ball     = graph.Compile(graph.AddShader(dye, pile));
    const auto  nap      = graph.SheenNode(Color{0.23f, 0.036f, 0.08f}, 0.46f, "MICROFIBER");
    const auto  weave    = graph.DiffuseNode(Color{0.101f, 0.003f, 0.017f}, 0.56f);
    const auto  backdrop = graph.Compile(graph.AddShader(weave, nap));
    scene.CreateChild<Mesh>(cloth, backdrop);
    scene.CreateChild<Mesh>(std::make_shared<SphereGeometry>(0.84f, 192, 128), ball);
}

/**
 * @brief Sweep a taper along a centerline using a transported normal frame.
 * @param path World coordinates and radius of each cross section.
 * @param vertices Destination for smooth radial normals and positions.
 * @param faces Triangle indices into the shared vertex buffer.
 */
void Sweep(
    const std::array<glm::vec4, kPoints>& path,
    std::vector<Vertex>&                  vertices,
    std::vector<std::uint32_t>&           faces) {
    glm::vec3 u{1, 0, 0};
    for (unsigned i = 0; i < path.size(); ++i) {
        const auto before    = glm::vec3(path[i ? i - 1 : i]);
        const auto after     = glm::vec3(path[i + 1 < path.size() ? i + 1 : i]);
        const auto direction = glm::normalize(after - before);
        if (i == 0 && std::abs(direction.x) > 0.9f) {
            u = {0, 1, 0};
        }
        const auto v          = glm::normalize(glm::cross(direction, u));
        u                     = glm::cross(v, direction);
        const auto       ring = static_cast<std::uint32_t>(vertices.size());
        const std::array axes{u, v, -u, -v};
        for (unsigned j = 0; j < kSides; ++j) {
            Vertex vertex{};
            vertex.position_.Set(glm::vec3(path[i]) + path[i].w * axes[j]);
            vertex.normal_.Set(axes[j]);
            vertex.uv_ = {float(j) / kSides, float(i) / (kPoints - 1)};
            vertices.push_back(vertex);
            if (i) {
                const auto a = ring + j;
                const auto b = ring + (j + 1) % kSides;
                faces.insert(faces.end(), {a - kSides, b - kSides, b, a - kSides, b, a});
            }
        }
    }
}

/**
 * @brief Grow deterministic copper fibers and export their original centerlines.
 * @param scene Receives one undercoat and a triangle mesh for each tone.
 * @param directory Output directory for the independent Cycles curve reference.
 * @throws std::exception If the reference data or a strand mesh cannot be created.
 */
void Groom(Scene& scene, const std::filesystem::path& directory) {
    constexpr std::array colors{
        Color{0.092f, 0.019f, 0.009f},
        Color{0.245f, 0.056f, 0.017f},
        Color{ 0.46f, 0.126f, 0.032f},
        Color{ 0.74f, 0.285f, 0.078f}
    };
    constexpr std::uint32_t count = colors.size() * kPerShade;
    static_assert(std::endian::native == std::endian::little && sizeof(glm::vec4) == 16);
    std::ofstream guide;
    guide.exceptions(std::ios::badbit | std::ios::failbit);
    guide.open(directory / "strands.bin", std::ios::binary);
    const std::array<std::uint32_t, 2> header{count, kPoints};
    guide.write(reinterpret_cast<const char*>(header.data()), sizeof(header));

    ShaderGraph graph;
    const auto  coat = graph.Diffuse(Color{0.095f, 0.021f, 0.007f}, 0.51f);
    scene.CreateChild<Mesh>(std::make_shared<SphereGeometry>(0.806f, 112, 72), coat);
    std::mt19937 random{92371};
    const auto   unit = [&] { return float(random() >> 8) / 16777216.f; };
    for (std::uint32_t shade = 0; shade < colors.size(); ++shade) {
        std::vector<Vertex>        vertices;
        std::vector<std::uint32_t> indices;
        vertices.reserve(kPerShade * kPoints * kSides);
        indices.reserve(kPerShade * (kPoints - 1) * kSides * 6);
        for (unsigned strand = 0; strand < kPerShade; ++strand) {
            /*
             * Start just inside the undercoat. Neighboring fibers follow
             * the same curved flow with independent length, curl and tilt.
             */
            const float     y      = 2.f * unit() - 1.f;
            const float     radius = std::sqrt(1.f - y * y);
            const float     phi    = kTurn * unit();
            const glm::vec3 n{radius * std::cos(phi), y, radius * std::sin(phi)};
            const glm::vec3 wind{
                0.33f + 0.24f * std::sin(7.f * n.y + 4.f * n.x),
                -0.9f,
                0.19f * std::cos(9.f * n.x)};
            const auto flow = glm::normalize(
                wind - n * glm::dot(wind, n) + 0.82f * glm::cross(glm::vec3{0.15f, 0.36f, 1.f}, n));
            const auto                     side   = glm::cross(n, flow);
            const float                    length = 0.16f + 0.14f * unit();
            const float                    lean   = 0.7f * (unit() - 0.5f);
            const float                    lift   = 0.49f + 0.44f * unit();
            const float                    phase  = kTurn * unit();
            const float                    thick  = 0.00265f + 0.00135f * unit();
            std::array<glm::vec4, kPoints> path;
            for (unsigned i = 0; i < kPoints; ++i) {
                const float t    = float(i) / (kPoints - 1);
                const float curl = lean + 0.085f * std::sin(phase + 5.f * t);
                const auto  p    = 0.794f * n + length * t *
                                                ((lift - 0.33f * t) * n +
                                                 (0.35f + 0.54f * t) * flow + curl * side);
                path[i] = {p, thick * (1.f - 0.965f * t * t)};
            }
            guide.write(reinterpret_cast<const char*>(&shade), sizeof(shade));
            guide.write(reinterpret_cast<const char*>(path.data()), sizeof(path));
            Sweep(path, vertices, indices);
        }
        const auto material = graph.PrincipledNode(colors[shade], 0.43f, 0.04f);
        graph.Set(material, "specular", 0.28f);
        scene.CreateChild<Mesh>(
            std::make_shared<Geometry>(std::move(vertices), std::move(indices)),
            graph.Compile(material));
    }
    guide.close();
}

}

/**
 * @brief Compare the two renderers on the exact same geometry and three sun directions.
 * @param directory Output files for the path image and source scene.
 * @param device Required backend for the native render.
 * @param hair Capture swept strands instead of velvet.
 * @param samples Requested paths per pixel.
 * @throws std::exception On an incomplete device frame, bad output or invalid input.
 */
void WriteFiberGallery(
    const std::filesystem::path& directory,
    TraceBackend                 device,
    bool                         hair,
    unsigned                     samples) {
    if (!samples) {
        throw std::invalid_argument("A fiber study needs a positive sample count");
    }
    std::filesystem::create_directories(directory);
    Scene scene;
    scene.background_ = Color{0.009f, 0.013f, 0.026f};
    const std::array<float, 6> studio{0.08f, 0.07f, 0.08f, 0.08f, 0.07f, 0.08f};
    scene.environment_ = Environment::FromEquirectangular({2, 1}, studio);
    OrthographicCamera camera{-1.145f, 1.145f, 1.145f, -1.145f};
    camera.position_.Set(0, 0, 5);
    const auto key  = scene.CreateChild<DirectionalLight>(Color{1.f, 0.86f, 0.78f}, 3.05f);
    const auto rim  = scene.CreateChild<DirectionalLight>(Color{1.f, 0.72f, 0.47f}, 4.1f);
    const auto fill = scene.CreateChild<DirectionalLight>(Color{0.54f, 0.66f, 1.f}, 1.18f);
    key->position_.Set(-1.f, 1.1f, 0.87f);
    rim->position_.Set(1.f, 0.63f, -0.86f);
    fill->position_.Set(0.85f, -0.53f, 0.56f);
    if (hair) {
        Groom(scene, directory);
    } else {
        Velvet(scene);
    }
    Renderer renderer;
    renderer.options_.backend_ = device;
    renderer.SetSize(kResolution, kResolution);
    renderer.SetSampling(samples, 2);
    {
        auto capture = Detail::CaptureTraceScene(scene, camera, renderer.options_);
        Detail::PrepareTraceGeometry(capture, {});
        Detail::WritePacket(directory, capture, renderer.options_, nullptr, 1.f, &scene);
    }
    const auto frame = renderer.Render(scene, camera);
    if (!frame || frame.backend_ != device ||
        frame.gpu_integration_ != (device != TraceBackend::CPU) || frame.denoised_ ||
        frame.linear_pixels_.size() != kResolution * kResolution ||
        frame.sampling_.paths_ != std::uint64_t{kResolution} * kResolution * samples) {
        throw std::runtime_error("Fiber gallery path capture failed " + frame.error_);
    }
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(directory / "native.bin", std::ios::binary);
    static_assert(sizeof(Color) == 4 * sizeof(float));
    output.write(
        reinterpret_cast<const char*>(frame.linear_pixels_.data()),
        frame.linear_pixels_.size() * sizeof(Color));
    output.close();
}

}

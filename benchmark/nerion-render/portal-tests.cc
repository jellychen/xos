/**
 * @file portal-tests.cc
 * @brief Analytic zero-bounce probes for ray portals on host and device integrators.
 */

#include "portal-tests.h"
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/tracer/trace-bvh.h"

#include <glm/geometric.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Require independent path and preview programs for shared signed inputs.
 * @throws std::runtime_error For a lost dependency or a surviving path-only register.
 */
void CheckPortalPrograms() {
    /*
     * A producer used only as the exit remains executable on paths. Its
     * uniform white preview has neither geometry inputs nor sampled masks.
     */
    ShaderGraph graph;
    const auto  point    = graph.Geometry().position_;
    const auto  exit     = graph.VectorMath("ADD", point, glm::vec3{2, 0, 0});
    const auto  tint     = graph.VectorMath("MULTIPLY", point, glm::vec3{0.25f});
    const auto  material = graph.RayPortal(1.f, exit);
    const auto* preview  = material.ForwardGraph();
    if (!preview || !preview->HasRayPortal() || !material.HasRayPortal() ||
        !material.Standard()->view_response_ || preview->Standard()->view_response_ ||
        preview->Standard()->closures_ || !preview->Transparent() || material.Transparent()) {
        throw std::runtime_error("Portal position leaked into the raster program");
    }
    /*
     * The same position is now needed by the preview tint. Cutting the
     * exit connection must retain that dependency and the prior snapshot.
     */
    const auto  colored = graph.RayPortal(tint, exit);
    const auto* shared  = colored.ForwardGraph();
    if (!shared || !shared->HasRayPortal() || !shared->Standard()->view_response_ ||
        preview->Standard()->view_response_) {
        throw std::runtime_error("Portal pruning removed the shared tint or changed a snapshot");
    }
}

/**
 * @brief Aim a grid of rays at a shared edge and verify half-open distance bounds.
 * @throws std::runtime_error If a crack, silhouette leak or invalid weight is found.
 */
void CheckSharedEdge() {
    using Detail::TracePrimitive;
    using Detail::TraceRay;
    constexpr glm::vec4 a{2, -2.25f, -1, 0};
    constexpr glm::vec4 b{4, -2.25f, -1, 0};
    constexpr glm::vec4 c{2, 2.25f, -1, 0};
    constexpr glm::vec4 d{4, 2.25f, -1, 0};
    const std::array    triangles{TracePrimitive{{a, b, c}}, TracePrimitive{{c, b, d}}};
    const auto          nodes = Detail::BuildTraceBvh(triangles, {});

    /*
     * Both faces share the center (3,0,-1). Vary the direction and
     * origin while keeping the same endpoint as the portal fixture.
     */
    for (unsigned y = 0; y < 32; ++y) {
        for (unsigned x = 0; x < 64; ++x) {
            const glm::vec3 start{-1.9f + x * 0.028f, -0.65f + y * 0.041f, 1};
            const auto      offset = glm::vec3{3, 0, -1} - start;
            const TraceRay  ray{
                 {                 start,  0},
                 {glm::normalize(offset), 10}
            };
            const auto hit = Detail::TraceClosest(nodes, triangles, ray);
            if (hit.triangle_ >= triangles.size() ||
                !(std::abs(hit.distance_ - glm::length(offset)) < 1.e-5f && hit.u_ >= 0 &&
                  hit.v_ >= 0 && hit.u_ + hit.v_ <= 1.f)) {
                throw std::runtime_error("Portal ray missed the shared diagonal");
            }
        }
    }
    /*
     * The single triangle's bounding box includes both sides of the
     * diagonal. A nearby ray clearly outside must remain a miss.
     */
    const auto first = std::span{triangles}.first<1>();
    const auto leaf  = Detail::BuildTraceBvh(first, {});
    const auto hits  = [&](float x, float lower, float upper) {
        const TraceRay ray{
             {x, 0,  1, lower},
             {0, 0, -1, upper}
        };
        return Detail::TraceClosest(leaf, first, ray).triangle_ != Detail::TraceHit::miss_;
    };
    constexpr float kEpsilon = std::numeric_limits<float>::epsilon();
    if (!hits(3.f, 2.f, 3.f) || hits(3.f, 0.f, 2.f) || hits(3.f + 8 * kEpsilon, 0.f, 3.f)) {
        throw std::runtime_error("Portal ray escaped the triangle or its distance interval");
    }
}

/**
 * @brief Compare every linear pixel with a deterministic result on the requested backend.
 * @param renderer Integrator with a fixed sample count and no ordinary bounces.
 * @param scene Geometry and lights for this probe.
 * @param camera Orthographic eye looking along negative Z.
 * @param expected Premultiplied linear radiance and film coverage.
 * @param name Probe description included in any failure.
 * @throws std::runtime_error On an invalid frame, device fallback or pixel mismatch.
 */
void CheckFrame(
    Renderer&     renderer,
    const Scene&  scene,
    const Camera& camera,
    glm::vec4     expected,
    const char*   name) {
    const auto frame = renderer.Render(scene, camera);
    const auto size  = renderer.options_.size_;
    if (!frame || frame.backend_ != renderer.options_.backend_ ||
        frame.gpu_integration_ != (frame.backend_ != TraceBackend::CPU) ||
        frame.linear_pixels_.size() != std::size_t(size.width_) * size.height_) {
        throw std::runtime_error(std::string{name} + " produced an invalid frame " + frame.error_);
    }
    for (const auto& pixel : frame.linear_pixels_) {
        const glm::vec4 actual{pixel.r_, pixel.g_, pixel.b_, pixel.a_};
        for (unsigned channel = 0; channel < 4; ++channel) {
            if (!(std::abs(actual[channel] - expected[channel]) < 2.e-5f)) {
                throw std::runtime_error(
                    std::string{name} + " channel " + std::to_string(channel) + " expected " +
                    std::to_string(expected[channel]) + ", got " + std::to_string(actual[channel]));
            }
        }
    }
}

/**
 * @brief Distinguish an omitted position from an explicit origin beyond the near emitter.
 * @param renderer Integrator retained across material replacements.
 * @param camera Eye whose far plane lies immediately behind the portal.
 * @throws std::runtime_error If a destination, clip interval or tint is lost.
 */
void CheckDestinations(Renderer& renderer, const Camera& camera) {
    Scene       scene;
    ShaderGraph graph;
    scene.background_ = Color{1, 0.5f, 0.25f, 1};

    /*
     * Offset the shared square along X so even a ray launched exactly at
     * the world origin falls strictly inside one of the two triangles.
     */
    const auto panel = std::make_shared<PlaneGeometry>();
    const auto front = scene.CreateChild<Mesh>(panel, graph.RayPortal({0.5f, 0.25f, 1}));
    front->position_.Set(0.125f, 0, 2);
    CheckFrame(renderer, scene, camera, {0.5f, 0.125f, 0.25f, 1}, "Portal background tint");

    /*
     * The near panel is outside the camera frustum. An explicit origin
     * skips that panel, and the second is farther away than the original
     * camera range even when measured from the new origin.
     */
    scene.CreateChild<Mesh>(panel, graph.Emission({1, 0, 0}))->position_.Set(0.125f, 0, 1);
    scene.CreateChild<Mesh>(panel, graph.Emission({0, 1, 0}))->position_.Set(0.125f, 0, -4);
    CheckFrame(renderer, scene, camera, {0.5f, 0, 0, 1}, "Unconnected portal position");
    front->SetMaterial(graph.RayPortal(1.f, glm::vec3{}));
    CheckFrame(renderer, scene, camera, {0, 1, 0, 1}, "Explicit portal origin");
}

/**
 * @brief Redirect a camera ray using signed three-channel programs and edit their inputs.
 * @param renderer Integrator retaining its scene and material caches.
 * @param camera Eye looking through the first panel.
 * @throws std::runtime_error If a vector is clamped, a distance is scaled or an edit is stale.
 */
void CheckRedirection(Renderer& renderer, const Camera& camera) {
    Scene       scene;
    ShaderGraph graph;
    scene.background_ = Color{0, 0, 0, 1};

    /*
     * The ray leaves (2,-1,1) in direction (-3,0,-4). The five-unit
     * segment tests normalization separately from the point it reaches.
     */
    const auto eye       = graph.LightPath();
    const auto shift     = graph.Multiply(eye, 2.f);
    const auto position  = graph.Xyz(shift, -1.f, eye);
    const auto direction = graph.Xyz(graph.Multiply(eye, -3.f), 0.f, graph.Multiply(eye, -4.f));
    const auto portal    = graph.RayPortalNode(graph.Rgb(eye, 0.5f, 0.25f), position, direction);
    const auto original  = graph.Compile(portal);
    const auto panel     = std::make_shared<PlaneGeometry>();
    const auto front     = scene.CreateChild<Mesh>(panel, original);
    front->position_.Set(0.125f, 0, 2);

    /*
     * Encode the new segment length, camera classification and portal count
     * in the first emitter. The other emitter is reachable only after editing X.
     */
    const auto length = graph.Multiply(graph.Output(eye, "rayLength"), 0.125f);
    const auto probe  = graph.Emission(graph.Rgb(length, eye, graph.Output(eye, "portalDepth")));
    scene.CreateChild<Mesh>(panel, probe)->position_.Set(-0.875f, -1, -3);
    scene.CreateChild<Mesh>(panel, graph.Emission({0, 1, 0}))->position_.Set(2.125f, -1, -3);
    constexpr glm::vec4 kOriginal{0.625f, 0.5f, 0.25f, 1};
    CheckFrame(renderer, scene, camera, kOriginal, "Programmed portal direction");
    graph.Set(shift, "b", 5.f);
    front->SetMaterial(graph.Compile(portal));
    CheckFrame(renderer, scene, camera, {0, 0.5f, 0, 1}, "Edited portal destination");
    front->SetMaterial(original);
    CheckFrame(renderer, scene, camera, kOriginal, "Restored portal snapshot");

    /*
     * A nonzero direction remains a direction even when its squared
     * length cannot be represented as a nonzero finite float.
     */
    for (const float scale : {1.e-25f, 1.e25f}) {
        ShaderGraph replacement;
        front->SetMaterial(replacement.RayPortal(
            {1, 0.5f, 0.25f}, glm::vec3{2, -1, 1}, glm::vec3{-3, 0, -4} * scale));
        CheckFrame(renderer, scene, camera, kOriginal, "Scaled portal direction");
    }
}

/**
 * @brief Separate transparent skips, portal crossings and ordinary ray depth.
 * @param renderer Integrator with no ordinary bounces.
 * @param camera Eye looking through the portal pair.
 * @throws std::runtime_error If the exposed path counters alias or change the camera flag.
 */
void CheckHistory(Renderer& renderer, const Camera& camera) {
    Scene       scene;
    ShaderGraph graph;
    scene.background_ = Color{0, 0, 0, 1};
    const auto panel  = std::make_shared<PlaneGeometry>();
    const auto portal = graph.RayPortal();
    scene.CreateChild<Mesh>(panel, portal)->position_.Set(0.125f, 0, 2);
    scene.CreateChild<Mesh>(panel, portal)->position_.Set(0.125f, 0, 1);

    /*
     * Half the camera flag and the integer bounce count occupy distinct
     * ranges. A transparent alpha rejection increments just the green lane.
     */
    const auto eye   = graph.LightPath();
    const auto red   = graph.Multiply(graph.Output(eye, "portalDepth"), 0.25f);
    const auto green = graph.Multiply(graph.Output(eye, "transparentDepth"), 0.125f);
    const auto blue  = graph.Sum(graph.Multiply(eye, 0.5f), graph.Output(eye, "rayDepth"));
    const auto probe = graph.Emission(graph.Rgb(red, green, blue));
    scene.CreateChild<Mesh>(panel, probe)->position_.Set(0.125f, 0, 0);
    CheckFrame(renderer, scene, camera, {0.5f, 0.25f, 0.5f, 1}, "Two portal crossings");
    MeshBasicMaterial mask;
    mask.color_.a_          = 0.25f;
    mask.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
    scene.CreateChild<Mesh>(panel, mask)->position_.Set(0.125f, 0, 1.5f);
    CheckFrame(renderer, scene, camera, {0.5f, 0.375f, 0.5f, 1}, "Portal and opacity counters");
}

/**
 * @brief Reach a light after exactly 32 crossings and reject a 33rd crossing.
 * @param renderer Integrator sharing the transparent budget across a path.
 * @param camera Eye looking at the repeating panel.
 * @throws std::runtime_error For an off-by-one limit or failure to revisit a triangle.
 */
void CheckCycle(Renderer& renderer, const Camera& camera) {
    Scene       scene;
    ShaderGraph graph;
    scene.background_ = Color{0, 0, 0, 1};

    /*
     * Return to Z=3 until the last permitted crossing. Switching to Z=1
     * skips the same polygon and exposes the emitter. Both candidate loops
     * have a finite authored exit, even if the renderer misses its limit.
     */
    const auto depth  = graph.Output(graph.LightPath(), "portalDepth");
    const auto repeat = graph.Math("LESS_THAN", depth, 31.f);
    const auto z      = graph.Sum(1.f, graph.Multiply(repeat, 2.f));
    const auto portal = graph.RayPortalNode(1.f, graph.Xyz(0.f, 0.f, z));
    const auto panel  = std::make_shared<PlaneGeometry>();
    const auto front  = scene.CreateChild<Mesh>(panel, graph.Compile(portal));
    front->position_.Set(0.125f, 0, 2);
    const auto light = graph.Emission(graph.Multiply(depth, 1.f / 32.f));
    scene.CreateChild<Mesh>(panel, light)->position_.Set(0.125f, 0, 0);
    CheckFrame(renderer, scene, camera, {1, 1, 1, 1}, "Portal exit at transparent limit");
    graph.Set(repeat, "b", 32.f);
    front->SetMaterial(graph.Compile(portal));
    CheckFrame(renderer, scene, camera, {0, 0, 0, 1}, "Portal cycle termination");
}

/**
 * @brief Check selection probability compensation and additive emission without sampling noise.
 * @param renderer Integrator selecting a discrete proposal at the last vertex.
 * @param camera Eye looking through a weighted pair of portals.
 * @throws std::runtime_error For a lost branch weight or incorrectly scaled emission.
 */
void CheckMixture(Renderer& renderer, const Camera& camera) {
    Scene       scene;
    ShaderGraph graph;
    scene.background_ = Color{1, 1, 1, 1};

    /*
     * Proportional colors give identical throughput for either selection
     * after division by its probability. The added emitter contributes once.
     */
    const auto dim   = graph.RayPortalNode({0.5f, 0.25f, 0.125f});
    const auto full  = graph.RayPortalNode({1, 0.5f, 0.25f});
    const auto pair  = graph.MixShader(dim, full, 0.5f);
    const auto glow  = graph.EmissionNode({0, 0, 0.125f});
    const auto mixed = graph.Compile(graph.AddShader(pair, glow));
    const auto front = scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(), mixed);
    front->position_.Set(0.125f, 0, 2);
    CheckFrame(renderer, scene, camera, {0.75f, 0.375f, 0.3125f, 1}, "Portal mixture gain");

    /*
     * Equal-strength red and green portals make the choice observable.
     * Each group of four primary samples must visit the second exit once.
     */
    const auto red   = graph.RayPortalNode({1, 0, 0});
    const auto green = graph.RayPortalNode({0, 1, 0});
    front->SetMaterial(graph.Compile(graph.MixShader(red, green, 0.25f)));
    renderer.SetSampling(4, 0);
    CheckFrame(renderer, scene, camera, {0.75f, 0.25f, 0, 1}, "Stratified portal mixture");
    renderer.SetSampling(1, 0);
}

/**
 * @brief Transmit camera rays but keep portal geometry opaque to direct visibility tests.
 * @param renderer Integrator drawing the same receiver before and after adding an occluder.
 * @param camera Eye on the normal of the diffuse receiver.
 * @throws std::runtime_error For spurious portal lighting or a redirected shadow ray.
 */
void CheckVisibility(Renderer& renderer, const Camera& camera) {
    Scene       scene;
    ShaderGraph graph;
    scene.background_ = Color{0, 0, 0, 1};

    /*
     * The light compensates the Lambert factor and the 45 degree cosine.
     * The shadow ray crosses X=1 at Z=1, well outside the camera footprint.
     */
    const auto panel = std::make_shared<PlaneGeometry>();
    scene.CreateChild<Mesh>(panel, graph.Diffuse(1.f))->position_.Set(0.125f, 0, 0);
    scene.CreateChild<Mesh>(panel, graph.RayPortal({0.5f, 1, 0.25f}))->position_.Set(0.125f, 0, 2);
    constexpr float kEnergy = std::numbers::pi_v<float> * std::numbers::sqrt2_v<float>;
    scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, kEnergy)->position_.Set(1, 0, 1);
    CheckFrame(renderer, scene, camera, {0.5f, 1, 0.25f, 1}, "Illumination through portal");
    auto blocker  = graph.RayPortal();
    blocker.side_ = MaterialSide::DOUBLE;
    scene.CreateChild<Mesh>(panel, blocker)->position_.Set(1.125f, 0, 1);
    CheckFrame(renderer, scene, camera, {0, 0, 0, 1}, "Portal shadow occlusion");
}

}  // namespace

/**
 * @brief Exercise deterministic portal transport in a two-by-two orthographic film.
 * @param backend Explicit CPU or GPU integrator with no fallback.
 * @throws std::runtime_error If the device or any resulting pixel is incorrect.
 */
void CheckPortalTransport(TraceBackend backend) {
    if (backend == TraceBackend::CPU) {
        CheckSharedEdge();
        CheckPortalPrograms();
    }
    Renderer renderer;
    renderer.options_.backend_ = backend;
    renderer.SetSize(2, 2);
    renderer.SetSampling(1, 0);

    /*
     * Only the entry panel lies between the original clipping planes.
     * Launches from that panel must use the full world-space interval.
     */
    OrthographicCamera camera{-0.025f, 0.025f, 0.025f, -0.025f, 0.1f, 2.25f};
    camera.position_.Set(0, 0, 4);
    CheckDestinations(renderer, camera);
    CheckRedirection(renderer, camera);
    CheckHistory(renderer, camera);
    CheckCycle(renderer, camera);
    CheckMixture(renderer, camera);
    CheckVisibility(renderer, camera);
}

}  // namespace XOS::Nerion::Test

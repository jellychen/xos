/**
 * @file trace-signal-tests.cc
 * @brief Require identical transport for shared and independent material evaluations.
 */

#include "trace-signal-tests.h"
#include "image-programs.h"
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/scene/capture/captured-normal.h"
#include "../../components/nerion-render/svm/closure-set.h"
#include "../../components/nerion-render/svm/shared-signals.h"
#include "../../components/nerion-render/tracer/trace-device-scene.h"
#include "../../components/nerion-render/tracer/trace-gpu-work.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Check shading precision without changing the geometry exchange representation.
 * @throws std::runtime_error If a pole, octant or geometric fallback is lost.
 */
void CheckTraceNormals() {
    using Detail::CapturedNormal;
    const auto decode = [](glm::vec3 source) {
        return Detail::CaptureNormal(source, CapturedNormal::OCTAHEDRAL);
    };

    /*
     * A missing direction must select the geometric normal on every backend.
     * Retain the magnitude of nonuniformly transformed normals in raw packets.
     */
    const glm::vec3 missing{};
    const glm::vec3 invalid{std::numeric_limits<float>::infinity(), 0, 0};
    const glm::vec3 source{1, 2, -3};
    if (decode(missing) != missing || decode(invalid) != missing ||
        Detail::CaptureNormal(source, CapturedNormal::FLOAT32) != source) {
        throw std::runtime_error("Vertex normal fallback or exchange precision changed");
    }

    /*
     * The lower-hemisphere direction maps to unsigned grid coordinates
     * (54613, 60074). Test its decoded value separately from the angular
     * bound so that bypassing the encoding does not pass the test.
     */
    const glm::vec3 folded{0.26724544f, 0.53449106f, -0.8018099f};
    if (!(glm::distance(decode(source), folded) < 5.e-7f)) {
        throw std::runtime_error("Incorrect folded vertex normal");
    }

    /*
     * Cover both poles, all octants and the fold along the equator.
     */
    for (int i = 0; i < 27; ++i) {
        const glm::vec3 v{i % 3 - 1, i / 3 % 3 - 1, i / 9 - 1};
        if (v == missing) {
            continue;
        }
        const auto direction = decode(v);
        if (!(std::abs(glm::length(direction) - 1.f) < 2.e-7f &&
              glm::distance(direction, glm::normalize(v)) < 7.e-5f)) {
            throw std::runtime_error("Unstable octahedral vertex normal");
        }
    }
}

/**
 * @brief Replace smooth normals without changing position buffers or the material.
 * @param renderer Synchronous device reused for every edit.
 * @throws std::runtime_error If a shading stream goes stale or traversal is rebuilt.
 */
void CheckTraceNormalEdits(Renderer& renderer) {
    /*
     * Emit the shading normal itself. Positive components keep all three
     * values observable without an output transfer or a lighting factor.
     */
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 3);
    ShaderGraph graph;
    const auto  plane = std::make_shared<PlaneGeometry>(4, 4);
    const auto  root  = graph.EmissionNode(graph.Geometry().normal_);
    scene.CreateChild<Mesh>(plane, graph.Compile(root));
    const auto check = [&](Vec3 normal, glm::vec3 expected, bool reused) {
        std::array<Vec3, 4> normals;
        normals.fill(normal);
        plane->SetNormals(normals);
        const auto frame = renderer.Render(scene, camera);
        if (!frame || frame.backend_ != renderer.options_.backend_ ||
            frame.gpu_integration_ != (frame.backend_ != TraceBackend::CPU) ||
            frame.acceleration_reused_ != reused || frame.linear_pixels_.empty()) {
            throw std::runtime_error("Unexpected trace device or traversal update " + frame.error_);
        }
        for (const auto pixel : frame.linear_pixels_) {
            const glm::vec3 color{pixel.r_, pixel.g_, pixel.b_};
            if (!(glm::distance(color, expected) < 1.e-6f)) {
                throw std::runtime_error("Unexpected normal signal after a shading edit");
            }
        }
    };

    /*
     * The inclined direction has unsigned coordinates (55786, 32768).
     * A zero vector selects the face and has no octahedral rounding.
     */
    const Vec3      tilt{0.9208149f, 0, 0.39f};
    const glm::vec3 decoded{0.920825f, 0.0000200015f, 0.38997597f};
    check(tilt, decoded, false);
    check({}, {0, 0, 1}, true);
    check(tilt, decoded, true);
}

/**
 * @brief Check rate estimation for queues with one synchronization per tile.
 * @throws std::runtime_error If a partial final batch distorts throughput or budget limits.
 */
void CheckQueuedTiming() {
    using namespace std::chrono_literals;
    constexpr unsigned kPixels = 16384;
    TraceOptions       options;
    options.gpu_batch_size_         = 4 * kPixels;
    options.gpu_dispatch_target_ms_ = 8;
    Detail::TraceGpuWork work{options};

    /*
     * Ten samples run in batches of four, four and two. Twenty milliseconds
     * for all ten is exactly the target time for a full dispatch.
     */
    for (unsigned i = 0; i < 32; ++i) {
        const auto batch = work.Samples(kPixels, 10);
        if (batch != 4) {
            throw std::runtime_error("Readback timing collapsed the queued dispatch budget");
        }
        work.ObserveQueued(kPixels, batch, 10, 20ms);
    }
    work.ObserveQueued(kPixels, 4, 10, 40ms);
    if (work.Samples(kPixels, 10) != 2) {
        throw std::runtime_error("Queued dispatch budget ignored a slower tile");
    }
    work.ObserveQueued(kPixels, 2, 9, 9ms);
    if (work.Samples(kPixels, 10) != 4) {
        throw std::runtime_error("Queued dispatch budget did not recover at the configured limit");
    }
    options.gpu_dispatch_target_ms_ = 0;
    Detail::TraceGpuWork fixed{options};
    fixed.ObserveQueued(kPixels, 4, 10, 400ms);
    if (fixed.Samples(kPixels, 10) != 4) {
        throw std::runtime_error("A fixed dispatch budget followed readback latency");
    }
}

/**
 * @brief Inspect the bound draw and the GPU directory before comparing pixels.
 * @param scene Test scene with a layered draw and an optional sampled light.
 * @param camera Camera used for the pending submission.
 * @param options Same device and path controls as the pending submission.
 * @param reads Expected number of fused receiver reads, zero for the independent control.
 * @param emitter Whether the scene includes a second layered emitter with one image read.
 * @throws std::runtime_error If scheduling, object binding or GPU packing changed the test.
 */
void CheckSchedule(
    const Scene&        scene,
    const Camera&       camera,
    const TraceOptions& options,
    unsigned            reads,
    bool                emitter) {
    auto capture = Detail::CaptureTraceScene(scene, camera, options);
    Detail::PrepareTraceGeometry(capture, {}, Detail::CapturedNormal::OCTAHEDRAL);
    std::optional<Detail::TraceDeviceScene> packed;
    if (options.backend_ != TraceBackend::CPU) {
        std::string_view reason;
        packed = Detail::PackTraceDeviceScene(capture, {}, options.backend_, reason);
        if (!packed) {
            throw std::runtime_error(std::string{reason});
        }
    }
    unsigned layers = 0, total = 0;
    for (std::size_t i = 0; i < capture.draws_.size(); ++i) {
        const auto* surface = capture.draws_[i].Material().Standard();
        if (!surface || !surface->closures_) {
            continue;
        }
        ++layers;
        const auto* plan = surface->closures_->PathSignals();
        if (bool(plan) != (reads != 0)) {
            throw std::runtime_error("Unexpected path signal schedule after object binding");
        }
        if (plan) {
            unsigned images{};
            bool     event{};
            for (const auto& row : plan->code_) {
                const auto op = unsigned(row.x) & Detail::kSvmOpMask;
                images += op == Detail::SharedSignals::kImageRgba;
                event |= op == unsigned(Detail::SvmOp::LIGHT_PATH);
            }
            total += images;
            if (!images || !event || plan->outputs_.size() != 2) {
                throw std::runtime_error("Shared path program lost a texture or light path input");
            }
        }
        if (packed) {
            const auto header    = static_cast<std::size_t>(packed->materials_.at(5 * i + 4).w);
            const auto directory = packed->vertices_.at(header + 3);
            if (!header || directory.y != 2.f ||
                directory.z != (plan ? float(plan->code_.size()) : 0.f)) {
                throw std::runtime_error("GPU material directory disagrees with the path schedule");
            }
        }
    }
    if (layers != 1u + unsigned(emitter) || total != reads + unsigned(emitter && reads)) {
        throw std::runtime_error("Unexpected number of layered draws or linked texture reads");
    }
}

}

/**
 * @brief Render paired snapshots through direct lighting, continuation and reflection.
 * @param backend Explicit tracer used for every frame, without a device fallback.
 * @throws std::runtime_error If edits are invisible or the two paths disagree.
 */
void CheckTraceSignals(TraceBackend backend) {
    CheckTraceNormals();
    CheckQueuedTiming();
    constexpr unsigned kWidth = 16, kHeight = 8;
    Renderer           renderer;
    renderer.options_.backend_ = backend;
    renderer.SetSize(kWidth, kHeight);
    renderer.SetSampling(1, 0);
    CheckTraceNormalEdits(renderer);
    renderer.SetSampling(4, 2);
    Scene      scene;
    const auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 3.f);
    sun->position_.Set(-2, 1, 1);
    const auto plane   = std::make_shared<PlaneGeometry>(2, 2);
    const auto initial = ImageLitProgram(0);
    const auto panel   = scene.CreateChild<Mesh>(plane, initial);
    panel->position_.Set(3, 0, 0);
    panel->rotation_.Set(0, -std::numbers::pi_v<float> / 2, 0);
    OrthographicCamera camera{-0.5f, 0.5f, 0.25f, -0.25f};
    camera.position_.Set(1.5f, 0, 0);
    camera.LookAt(3, 0, 0);

    /*
     * Alternate both layouts through the same renderer. A stale table, reused
     * program or silent fallback must fail even when the two images happen to match.
     */
    std::shared_ptr<Mesh> emitter;
    const auto            compare = [&](const MeshMaterial& material,
                             unsigned            reads,
                             const MeshMaterial* light = nullptr) {
        const auto render = [&](const MeshMaterial& value, unsigned expected) {
            panel->SetMaterial(value);
            if (light) {
                emitter->SetMaterial(expected ? *light : IndependentMaterial(*light));
            }
            CheckSchedule(scene, camera, renderer.options_, expected, light != nullptr);
            auto frame = renderer.Render(scene, camera);
            if (!frame || frame.backend_ != backend ||
                frame.gpu_integration_ != (backend != TraceBackend::CPU) ||
                frame.linear_pixels_.size() != kWidth * kHeight) {
                throw std::runtime_error(
                    "Unexpected trace signal device or output " + frame.error_);
            }
            return std::move(frame.linear_pixels_);
        };
        const auto control = render(IndependentMaterial(material), 0);
        const auto joined  = render(material, reads);
        double     total{};
        for (std::size_t i = 0; i < joined.size(); ++i) {
            const auto a       = joined[i];
            const auto b       = control[i];
            const auto matches = [](float x, float y) {
                return std::isfinite(y) && std::abs(x - y) <= 2.e-5f * std::max(1.f, std::abs(y));
            };
            if (!matches(a.r_, b.r_) || !matches(a.g_, b.g_) || !matches(a.b_, b.b_) ||
                !matches(a.a_, b.a_)) {
                throw std::runtime_error(
                    "Shared path signal mismatch at pixel " + std::to_string(i));
            }
            total += a.r_ + a.g_ + a.b_;
        }
        if (!(total > 0)) {
            throw std::runtime_error("Trace signal comparison produced an empty image");
        }
        return total / joined.size();
    };
    const auto first                  = compare(initial, 2);
    renderer.options_.allow_bindless_ = false;
    if (std::abs(first - compare(ImageLitProgram(42), 2)) < 1.e-4) {
        throw std::runtime_error("Replacing the dependent image graph did not affect lighting");
    }

    /*
     * The object selects the texel column. A camera ray and a reflected
     * ray read different rows of that column with different emission gains.
     * A glossy branch keeps both leaves live through diffuse constant folding.
     */
    sun->intensity_ = 0;
    renderer.SetSampling(2, 1);
    ShaderGraph graph;
    const auto  path  = graph.LightPath();
    const auto  row   = graph.Math("MULTIPLY_ADD", path, 0.5f, 0.25f);
    const auto  uv    = graph.Xyz(graph.ObjectInfo().alpha_, row, 0.f);
    const auto  image = graph.ImageTexture(SignalImage(false, false), uv);
    const auto  glow  = graph.EmissionNode(image, graph.Sum(graph.Output(path, "rayDepth"), 1.f));
    const auto  base  = graph.GlossyNode({0, 0, 0}, 0.4f);
    const auto  lit   = graph.Compile(graph.MixShader(base, glow, graph.Output(image, "alpha")));
    panel->object_color_.a_ = 0.125f;
    const auto left         = compare(lit, 1);
    panel->object_color_.a_ = 0.875f;
    const auto right        = compare(lit, 1);

    /*
     * Total internal reflection at 45 degrees turns the new -Z camera
     * direction into +X, reaching the same panel with a glossy event.
     */
    ShaderGraph boundary;
    const auto  glass = boundary.GlassNode({1, 1, 1}, 0.f, 0.5f);
    boundary.SetProperty(glass, "distribution", std::string{"GGX"});
    const auto mirror = scene.CreateChild<Mesh>(plane, boundary.Compile(glass));
    mirror->rotation_.Set(0, std::numbers::pi_v<float> / 4, 0);
    camera.position_.Set(0, 0, 1.5f);
    camera.LookAt(0, 0, 0);
    if (std::abs(left - right) < 1.e-4 || std::abs(right - compare(lit, 1)) < 1.e-4) {
        throw std::runtime_error("Trace signal output ignored object or incident ray changes");
    }

    /*
     * The only light now lies behind the camera. With no continuation,
     * the receiver must keep its two lookups across the emitter's program
     * and use them again during the direct-light mixture evaluation.
     */
    mirror->visible_ = false;
    camera.position_.Set(1.5f, 0, 0);
    camera.LookAt(3, 0, 0);
    emitter = scene.CreateChild<Mesh>(plane, lit);
    emitter->rotation_.Set(0, std::numbers::pi_v<float> / 2, 0);
    emitter->object_color_.a_ = 0.125f;
    renderer.SetSampling(8, 0);
    const auto direct         = compare(initial, 2, &lit);
    emitter->object_color_.a_ = 0.875f;
    if (std::abs(direct - compare(initial, 2, &lit)) < 1.e-5) {
        throw std::runtime_error("Direct lighting ignored the emitter's placement inputs");
    }
}

}

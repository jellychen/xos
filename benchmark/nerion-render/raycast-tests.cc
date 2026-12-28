/**
 * @file raycast-tests.cc
 * @brief Compare hidden and visible surfaces under connected material ray queries.
 */

#include "raycast-tests.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/svm/compiler.h"
#include "material-playback.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Force a register reschedule while both vector inputs depend on nested rays.
 * @details The arithmetic callback makes all seven operands and both selectors
 * observable without relying on a particular triangle intersection algorithm.
 * @throws std::exception If scheduling loses a source or overwrites a staged vector.
 */
void CheckQuerySchedule() {
    using Detail::SvmChannels;
    using Detail::SvmOp;
    using Detail::SvmValue;

    /*
     * Every intermediate is a small exact integer. The direct computation
     * uses the same weights but neither the compiler nor its register file.
     */
    const auto read = [](const void*,
                         glm::vec3 p,
                         glm::vec3 d,
                         float     length,
                         unsigned  field,
                         bool      local) noexcept {
        return p.x + 2 * p.y + 3 * p.z + 4 * d.x + 5 * d.y + 6 * d.z + 7 * length + 8 * field +
               9 * local;
    };
    Detail::ShadingPoint point;
    point.raycast_ = read;
    Detail::SvmCompiler                                     compiler;
    std::array<SvmValue, Detail::ShaderProgram::kLanes + 4> queries;
    float                                                   expected = 0;
    for (unsigned i = 0; i < queries.size(); ++i) {
        const float       t     = float(i + 1);
        const bool        local = (i & 1u) != 0;
        const SvmChannels origin{t, 2.f, 3.f}, axis{-1.f, 0.f, 1.f};
        const auto        first  = compiler.Raycast(origin, axis, t, 2, local, std::nullopt);
        const auto        second = compiler.Raycast(axis, origin, t, 4, !local, std::nullopt);
        queries[i] =
            compiler.Raycast({t, first, -t}, {second, t, 2.f}, first, i % 6, local, std::nullopt);
        const float a = read(nullptr, {t, 2, 3}, {-1, 0, 1}, t, 2, local);
        const float b = read(nullptr, {-1, 0, 1}, {t, 2, 3}, t, 4, !local);
        expected += read(nullptr, {t, a, -t}, {b, t, 2}, a, i % 6, local);
    }
    /*
     * All outputs would be alive at once in original order. Only a dependency
     * schedule that interleaves additions can fit the portable register budget.
     */
    auto sum = queries.front();
    for (std::size_t i = 1; i < queries.size(); ++i) {
        sum = compiler.Emit(SvmOp::ADD, sum, queries[i]);
    }
    const auto program = compiler.Finish(compiler.Terminal({sum, sum, sum}));
    if (program->Evaluate(1.f, 1.f, true, {}, {}, {}, point) != glm::vec3{expected}) {
        throw std::runtime_error("Reordered nested Raycast operands changed");
    }
}

/**
 * @brief Construct a panel with an optional second layer in the same object.
 * @param joined Include the layer at a quarter unit behind the visible one.
 * @param tilted Supply a known smooth normal to the hidden target.
 * @return Shared triangle data with a noncentral interior vertex.
 */
std::shared_ptr<Geometry> Panel(bool joined, bool tilted = false) {
    /*
     * Pixel centers on a quad diagonal can also hit its other triangle at
     * zero distance. Use a fan whose internal edges avoid those centers.
     */
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    for (unsigned i = 0; i <= unsigned(joined); ++i) {
        const auto  base   = 5 * i;
        const float z      = -0.25f * i;
        const auto  normal = tilted ? Vec3{0.6f, 0, 0.8f} : Vec3{};
        for (const Vec2 p : {
                 Vec2{-0.875f, -0.875f},
                 Vec2{ 0.875f, -0.875f},
                 Vec2{ 0.875f,  0.875f},
                 Vec2{-0.875f,  0.875f},
                 Vec2{0.1237f, 0.2135f}
        }) {
            vertices.push_back({
                {p.x_, p.y_, z},
                {},
                normal
            });
        }
        for (unsigned side = 0; side < 4; ++side) {
            indices.insert(indices.end(), {base + side, base + (side + 1) % 4, base + 4});
        }
    }
    return std::make_shared<Geometry>(std::move(vertices), std::move(indices));
}

/**
 * @brief Four rows of material queries sharing an orthographic camera and editable receiver.
 */
struct RaycastGrid {
    /**
     * @brief The camera sees only the frontmost of several parallel layers.
     */
    Scene              scene_;
    OrthographicCamera camera_{-4, 4, 4, -4};

    /**
     * @brief Final receiver and query retained across edits to a published graph.
     */
    ShaderGraph           graph_;
    ShaderLink            control_;
    std::shared_ptr<Mesh> receiver_;

    /**
     * @brief Assemble candidate surfaces with known distances and object identities.
     * @throws std::exception For invalid geometry or material compilation.
     */
    RaycastGrid() {
        scene_.SetHighQualityRendering(true);
        scene_.SetSsaa({.samples_ = 1});
        scene_.SetMsaaSamples(1);
        scene_.SetPostEffects({});
        scene_.SetScreenSpaceAmbientOcclusion(std::nullopt);
        scene_.SetScreenSpaceIndirectLight(std::nullopt);
        scene_.SetScreenSpaceReflections(std::nullopt);
        scene_.background_ = Color{0, 0, 0, 1};
        camera_.position_.Set(0, 0, 5);

        /*
         * A second candidate behind the nearest one exposes any-hit traversal.
         * The joined pair is the only panel with a local hidden target.
         */
        const auto  front = Panel(false);
        ShaderGraph hidden;
        const auto  wall = hidden.Emission({0, 0, 0});
        for (unsigned i = 0; i < 16; ++i) {
            const float x = 2.f * (i % 4) - 3.f, y = 3.f - 2.f * (i / 4);
            const auto  panel = i == 3 ? Panel(true) : i == 7 ? Panel(false, true) : front;
            receiver_         = scene_.CreateChild<Mesh>(panel, Material(i));
            receiver_->position_.Set(x, y, 0);
            if (i != 3) {
                scene_.CreateChild<Mesh>(i == 9 ? Panel(false, true) : front, wall)
                    ->position_.Set(x, y, -0.25f);
            }
            if (i == 1) {
                scene_.CreateChild<Mesh>(front, wall)->position_.Set(x, y, -0.5f);
            }
        }
    }

    /**
     * @brief Assemble a query and expose its selected sockets through an emission closure.
     * @param i Row-major panel number.
     * @return Immutable snapshot of the panel graph.
     * @throws std::exception If any expression cannot be connected or compiled.
     */
    MeshMaterial Material(unsigned i) {
        const glm::vec3 down{0, 0, -1};
        const auto      display = [&](const RaycastOutputs& ray) {
            return graph_.Emission(graph_.Rgb(ray.is_hit_, ray.self_hit_, ray.hit_distance_));
        };
        if (i == 0) {
            return display(graph_.Raycast());
        }
        if (i == 5 || i == 8) {
            /*
             * A displaced origin may intersect the source primitive itself.
             * Panel five ends exactly on it, including the far endpoint.
             */
            const glm::vec3 origin{i == 5 ? -1.f : -3.f, i == 5 ? 1.f : -1.f, 0.5f};
            return display(graph_.Raycast(i == 5 ? 0.5f : 0.75f, down, origin, true));
        }
        if (i == 6 || i == 7) {
            return display(graph_.Raycast(0.75f, down * (i == 6 ? 2.f : 0.f)));
        }
        if (i == 10) {
            const auto ray = graph_.Raycast(0.75f, down, glm::vec3{1, -1, -0.125f});
            return graph_.Emission(graph_.VectorMath("ABSOLUTE", ray.hit_position_));
        }
        if (i == 12) {
            /*
             * Read all three inputs from other nodes, including a live
             * normal and a length that cannot be folded to a constant.
             */
            const auto point  = graph_.Geometry();
            const auto origin = graph_.VectorMath("ADD", point.position_, glm::vec3{0, 0, 0.125f});
            const auto direction = graph_.VectorMath("MULTIPLY", point.normal_, glm::vec3{-1});
            const auto length    = graph_.Math("ADD", point.backfacing_, 0.75f);
            return display(graph_.Raycast(length, direction, origin));
        }
        const auto ray = graph_.Raycast(i == 4 ? 0.f : 0.75f, down, std::nullopt, i == 2 || i == 3);
        if (i == 9) {
            return graph_.Emission(graph_.VectorMath("ABSOLUTE", ray.hit_normal_));
        }
        if (i == 11) {
            /*
             * The second origin and direction depend on the first intersection.
             * In screen space the first ray terminates on the visible surface.
             */
            const auto origin =
                graph_.VectorMath("ADD", ray.hit_position_, glm::vec3{0, 0, 0.125f});
            return display(graph_.Raycast(0.75f, ray.hit_normal_, origin));
        }
        if (i == 13) {
            const auto blue = graph_.EmissionNode({0, 0, 1});
            const auto red  = graph_.EmissionNode({1, 0, 0});
            return graph_.Compile(graph_.MixShader(blue, red, ray.self_hit_));
        }
        if (i == 14) {
            /*
             * The other receiver is coplanar but belongs to a different
             * object with a tilted shading normal. Neither its depth nor
             * the ray origin identifies the object carrying this material.
             */
            const glm::vec3 from{3, 1, 0.375f};
            const auto      other  = graph_.Raycast(0.75f, down, from);
            const auto      local  = graph_.Raycast(0.75f, down, from, true);
            const auto      wrong  = graph_.Math("ADD", other.self_hit_, local.is_hit_);
            const auto      normal = graph_.SplitXyz(other.hit_normal_);
            return graph_.Emission(graph_.Rgb(other.is_hit_, wrong, normal[0]));
        }
        if (i == 15) {
            control_ = ray.is_hit_;
        }
        return display(ray);
    }

    /**
     * @brief Render a complete camera sample without a device or integration fallback.
     * @param renderer Explicit path device with a fixed sample budget.
     * @return Linear path result and completion metadata.
     * @throws std::runtime_error On a missing frame or incorrect path count.
     */
    TraceResult Render(Renderer& renderer) const {
        auto frame = renderer.Render(scene_, camera_);
        if (!frame || !frame.device_ || frame.backend_ != renderer.options_.backend_ ||
            frame.gpu_integration_ != (frame.backend_ != TraceBackend::CPU) || frame.denoised_ ||
            frame.sampling_.paths_ != 128 * 128 || frame.linear_pixels_.size() != 128 * 128) {
            throw std::runtime_error("Raycast integration failed " + frame.error_);
        }
        return frame;
    }
};

/**
 * @brief Inspect the interior of a panel independently of the reference renderer.
 * @param frame Unfiltered world-space query result.
 * @param i Panel from zero through fifteen.
 * @param target Expected RGB result at every tested sample.
 * @throws std::runtime_error For a nonfinite or incorrect channel.
 */
void CheckPanel(const TraceResult& frame, unsigned i, glm::vec3 target) {
    for (unsigned y = 12; y < 20; ++y) {
        for (unsigned x = 12; x < 20; ++x) {
            const auto& pixel =
                frame.linear_pixels_.at((32 * (i / 4) + y) * 128 + 32 * (i % 4) + x);
            const glm::vec3 rgb{pixel.r_, pixel.g_, pixel.b_};
            for (unsigned c = 0; c < 3; ++c) {
                if (!(std::abs(rgb[c] - target[c]) <= 1.e-4f)) {
                    throw std::runtime_error(
                        "Raycast panel " + std::to_string(i) + " channel " + std::to_string(c) +
                        " expected " + std::to_string(target[c]) + " measured " +
                        std::to_string(rgb[c]));
                }
            }
        }
    }
}

/**
 * @brief Alternate new graph pools with edits to the original published query.
 * @param grid Original scene with one editable receiver.
 * @param renderer Synchronous offscreen rasterizer.
 * @param directory Existing destination for the frame times in seconds.
 * @throws std::exception For a stale frame, unexpected pipeline or output error.
 */
void Playback(RaycastGrid& grid, auto& renderer, const std::filesystem::path& directory) {
    renderer.UseLinearOutput();
    const auto initial = renderer.RenderToImage(grid.scene_, grid.camera_);
    const auto builds  = renderer.ForwardPipelineBuildCount();
    if (initial.size_.width_ != 1280 || initial.size_.height_ != 720 ||
        initial.pixels_.size() != 1280 * 720 * 4 ||
        initial.pixels_.at(4 * (630 * 1280 + 1120)) != 255) {
        throw std::runtime_error("Invalid Raycast timing frame");
    }
    /*
     * Animate the direction so a stale output cannot pass by matching only
     * a static final color. Both directions use the same layout and images.
     */
    const auto edit = [&](unsigned step) {
        const glm::vec3 direction{0, 0, step % 2 == 0 ? 1.f : -1.f};
        if (step % 2 == 0) {
            ShaderGraph fresh;
            const auto  ray = fresh.Raycast(0.75f, direction);
            grid.receiver_->SetMaterial(
                fresh.Emission(fresh.Rgb(ray.is_hit_, ray.self_hit_, ray.hit_distance_)));
        } else {
            grid.graph_.Set(grid.control_, "direction", direction);
            grid.graph_.Set(grid.control_, "length", 0.5f + 0.25f * float(step + 1) / 60.f);
            grid.receiver_->SetMaterial(grid.graph_.Compile());
        }
    };
    edit(0);
    const auto miss = renderer.RenderToImage(grid.scene_, grid.camera_);
    if (miss.pixels_.at(4 * (630 * 1280 + 1120)) != 0 ||
        miss.pixels_.at(4 * (630 * 1280 + 1120) + 2) < 190) {
        throw std::runtime_error("Unchanged Raycast playback direction");
    }
    MeasureMaterialPlayback(renderer, grid.scene_, grid.camera_, initial, builds, edit, directory);
}

/**
 * @brief Export a complete linear raster frame from a required device.
 * @param grid Fixture with one editable panel and both visible and hidden candidates.
 * @param renderer Selected application rasterizer.
 * @param output Destination for tightly packed RGBA8.
 * @throws std::exception For a missing image or file error.
 */
void Preview(RaycastGrid& grid, auto& renderer, std::ofstream& output) {
    renderer.UseLinearOutput();
    const auto frame = renderer.RenderToImage(grid.scene_, grid.camera_);
    if (frame.pixels_.size() != 128 * 128 * 4) {
        throw std::runtime_error("Incomplete Raycast preview");
    }
    output.write(reinterpret_cast<const char*>(frame.pixels_.data()), frame.pixels_.size());
    /*
     * A new length and a fresh graph of the same structure must leave the
     * warmed pipeline intact. Read the changed panel before restoring it.
     */
    const auto     builds  = renderer.ForwardPipelineBuildCount();
    constexpr auto kCenter = (112 * 128 + 112) * 4;
    grid.graph_.Set(grid.control_, "length", 0.f);
    grid.receiver_->SetMaterial(grid.graph_.Compile());
    const auto edited = renderer.RenderToImage(grid.scene_, grid.camera_);
    if (frame.pixels_.at(kCenter) != 255 || edited.pixels_.at(kCenter) != 0 ||
        edited.pixels_.at(kCenter + 1) != 0 || edited.pixels_.at(kCenter + 2) != 0) {
        throw std::runtime_error("Raycast did not respond to a live length edit");
    }
    ShaderGraph fresh;
    const auto  ray = fresh.Raycast(0.75f, glm::vec3{0, 0, -1});
    grid.receiver_->SetMaterial(
        fresh.Emission(fresh.Rgb(ray.is_hit_, ray.self_hit_, ray.hit_distance_)));
    const auto restored = renderer.RenderToImage(grid.scene_, grid.camera_);
    if (restored.pixels_ != frame.pixels_ || renderer.ForwardPipelineBuildCount() != builds) {
        throw std::runtime_error("Replacing a Raycast graph changed its output or rebuilt the PSO");
    }

    /*
     * A mixed graph must relocate two distinct views, even when their
     * source depths come from the same prepass. The first ray points
     * into the panel and the second starts above a different placement.
     */
    ShaderGraph mixed;
    const auto  self  = mixed.Raycast(0.5f, glm::vec3{0, 0, -1});
    const auto  ao    = mixed.AmbientOcclusion(0.25f);
    const auto  other = mixed.Raycast(0.75f, glm::vec3{0, 0, -1}, glm::vec3{3, 1, 0.375f});
    grid.receiver_->SetMaterial(mixed.Emission(mixed.Rgb(self.self_hit_, ao.ao_, other.self_hit_)));
    const auto combined = renderer.RenderToImage(grid.scene_, grid.camera_);
    if (combined.pixels_.at(kCenter) != 255 || combined.pixels_.at(kCenter + 1) < 254 ||
        combined.pixels_.at(kCenter + 2) != 0) {
        throw std::runtime_error("Mixed AO and Raycast depth bindings changed");
    }
}

}

/**
 * @brief Measure warm realtime frames including graph edits and GPU synchronization.
 * @param backend Required raster backend, automatic for Dawn.
 * @param dawn Select the native WebGPU device.
 * @param angle Optional GLES library directory.
 * @param directory Existing destination for the timing report.
 * @throws std::exception On a device, graph, rendering or file failure.
 */
void MeasureRaycast(
    Backend                      backend,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory) {
    RaycastGrid grid;
    WithPlaybackRenderer(
        backend, dawn, angle, [&](auto& renderer) { Playback(grid, renderer, directory); });
}

/**
 * @brief Check all five outputs, then edit parameters and replace a complete graph.
 * @param trace Required integration backend.
 * @throws std::exception For stale material state, incorrect samples or a fallback.
 */
void CheckRaycast(TraceBackend trace) {
    CheckQuerySchedule();
    RaycastGrid grid;
    Renderer    renderer;
    renderer.options_.backend_ = trace;
    renderer.SetSize(128, 128);
    renderer.SetSampling(1, 0);
    const auto                      first = grid.Render(renderer);
    const std::array<glm::vec3, 16> expected{
        {{0, 0, 1},
         {1, 0, 0.25f},
         {0, 0, 0.75f},
         {1, 1, 0.25f},
         {0, 0, 0},
         {1, 1, 0.5f},
         {1, 0, 0.125f},
         {0, 0, 0.75f},
         {1, 1, 0.5f},
         {0.6f, 0, 0.8f},
         {1, 1, 0.25f},
         {1, 1, 0.125f},
         {1, 1, 0.125f},
         {0, 0, 1},
         {1, 0, 0.6f},
         {1, 0, 0.25f}}
    };
    for (unsigned i = 0; i < expected.size(); ++i) {
        CheckPanel(first, i, expected[i]);
    }
    grid.graph_.Set(grid.control_, "length", 0.125f);
    grid.receiver_->SetMaterial(grid.graph_.Compile());
    const auto edited = grid.Render(renderer);
    CheckPanel(edited, 15, {0, 0, 0.125f});
    ShaderGraph fresh;
    const auto  replacement = fresh.Raycast(0.75f, glm::vec3{0, 0, -1});
    grid.receiver_->SetMaterial(fresh.Emission(
        fresh.Rgb(replacement.is_hit_, replacement.self_hit_, replacement.hit_distance_)));
    const auto replaced = grid.Render(renderer);
    CheckPanel(replaced, 15, expected[15]);
    if (!edited.acceleration_reused_ || !replaced.acceleration_reused_) {
        throw std::runtime_error("Raycast material update rebuilt geometry");
    }
}

/**
 * @brief Render and serialize one comparison without changing graph connections.
 * @param backend Required raster device or automatic for paths and Dawn.
 * @param trace Required path backend.
 * @param dawn Select WebGPU raster mode.
 * @param angle Optional GLES library directory.
 * @param directory Existing output directory.
 * @throws std::exception On a device mismatch, graph failure or incomplete export.
 */
void WriteRaycastGrid(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory) {
    RaycastGrid grid;
    Renderer    renderer;
    renderer.options_.backend_ = trace;
    renderer.SetSize(128, 128);
    renderer.SetSampling(1, 0);
    auto snapshot = Detail::CaptureTraceScene(grid.scene_, grid.camera_, renderer.options_);
    Detail::PrepareTraceGeometry(snapshot, {});
    Detail::WritePacket(directory, snapshot, renderer.options_, nullptr, 1.f, &grid.scene_);
    std::ofstream output;
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output.open(directory / "native.bin", std::ios::binary);
    if (dawn) {
#if defined(NXR_RENDER_HAS_DAWN)
        WebGpuRenderer preview{128, 128, 1};
        Preview(grid, preview, output);
#else
        throw std::runtime_error("Native WebGPU disabled");
#endif
    } else if (backend != Backend::AUTOMATIC) {
        RealtimeRenderer preview{
            128, 128, {.backend_ = backend, .angle_library_directory_ = angle}
        };
        if (preview.GetBackend() != backend) {
            throw std::runtime_error("Unexpected Raycast raster device");
        }
        Preview(grid, preview, output);
    } else {
        const auto frame = grid.Render(renderer);
        static_assert(sizeof(Color) == 4 * sizeof(float));
        output.write(
            reinterpret_cast<const char*>(frame.linear_pixels_.data()),
            frame.linear_pixels_.size() * sizeof(Color));
    }
    output.close();
}

}

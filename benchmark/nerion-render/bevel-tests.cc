/**
 * @file bevel-tests.cc
 * @brief Probe signed corner normals, downstream shading and immutable snapshots.
 */

#include "bevel-tests.h"
#include "material-playback.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Four columns of boxes with pixel-aligned front faces and hard side normals.
 */
constexpr int kTile = 24, kWidth = 4 * kTile, kHeight = 3 * kTile;

/**
 * @brief Keep one graph and its mesh editable while retaining earlier published surfaces.
 */
struct BevelGrid {
    /**
     * @brief Camera looks down negative Z at a six-unit tall atlas.
     */
    Scene              scene_;
    OrthographicCamera camera_{-4, 4, 3, -3};

    /**
     * @brief Last diffuse surface, its editable pool and the custom normal's producer.
     */
    ShaderGraph           graph_;
    ShaderLink            control_;
    std::shared_ptr<Mesh> receiver_;

    /**
     * @brief Illuminate a front plane and both sides of its normal field asymmetrically.
     * @throws std::exception For invalid geometry or node declarations.
     */
    BevelGrid() {
        scene_.SetHighQualityRendering(true);
        scene_.SetSsaa({.samples_ = 1});
        scene_.SetMsaaSamples(1);
        scene_.SetPostEffects({});
        scene_.SetScreenSpaceAmbientOcclusion(std::nullopt);
        scene_.SetScreenSpaceIndirectLight(std::nullopt);
        scene_.SetScreenSpaceReflections(std::nullopt);
        scene_.background_ = Color{0, 0, 0, 1};
        camera_.position_.Set(0, 0, 5);
        const auto sun = scene_.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f);
        sun->position_.Set(0.8f, 0, 1.f);
        const auto box = std::make_shared<BoxGeometry>(1.5f, 1.5f, 1.5f);
        for (unsigned i = 0; i < 12; ++i) {
            const float x        = 2.f * (i % 4) - 3.f;
            const float y        = 2.f - 2.f * (i / 4);
            const auto  material = Material(i);
            if (i == 4) {
                /*
                 * Split off the right wall as a separate placement. A probe may
                 * cross it but must not incorporate it into the plane's normal.
                 */
                const auto plane = std::make_shared<PlaneGeometry>(1.5f, 1.5f);
                scene_.CreateChild<Mesh>(plane, material)->position_.Set(x, y, 0);
                const auto wall = std::make_shared<BoxGeometry>(0.125f, 1.5f, 1.f);
                scene_.CreateChild<Mesh>(wall, material)->position_.Set(x + 0.66f, y, -0.55f);
            } else {
                receiver_ = scene_.CreateChild<Mesh>(box, material);
                receiver_->position_.Set(x, y, -0.75f);
            }
        }
    }

    /**
     * @brief Encode signed normals as color and feed them to independent surface inputs.
     * @param i Row-major panel index from zero through eleven.
     * @return Immutable material retaining the original links for reference export.
     * @throws std::exception When compilation loses a connected socket.
     */
    MeshMaterial Material(unsigned i) {
        const auto display = [&](const ShaderLink& normal) {
            return graph_.Emission(
                graph_.VectorMath("MULTIPLY_ADD", normal, glm::vec3{0.5f}, glm::vec3{0.5f}));
        };
        if (i == 0) {
            return display(graph_.Bevel(0.f));
        }
        if (i == 2) {
            return display(graph_.Bevel(0.55f, 16, glm::vec3{0.6f, 0, 0.8f}));
        }
        if (i == 3) {
            const auto u = graph_.SplitXyz(graph_.Uv())[0];
            return display(graph_.Bevel(graph_.Multiply(u, 0.7f), 16, graph_.Geometry().normal_));
        }
        if (i == 5) {
            return display(graph_.Bevel(-0.5f, 2, glm::vec3{-0.6f, 0, 0.8f}));
        }
        if (i == 6) {
            const auto n      = graph_.Bevel(0.55f, 16);
            const auto factor = graph_.Math("ABSOLUTE", graph_.SplitXyz(n)[0]);
            const auto red    = graph_.EmissionNode({1, 0, 0});
            const auto blue   = graph_.EmissionNode({0, 0, 1});
            return graph_.Compile(graph_.MixShader(blue, red, factor));
        }
        if (i == 7) {
            return graph_.Emission(graph_.Fresnel(1.45f, graph_.Bevel(0.55f, 16)));
        }
        if (i == 8) {
            return graph_.Diffuse({0.85f, 0.7f, 0.4f});
        }
        if (i == 9) {
            return graph_.Diffuse({0.85f, 0.7f, 0.4f}, 0.f, graph_.Bevel(0.55f, 16));
        }
        if (i == 10) {
            /*
             * The surface tint and the normal must remain different programs.
             * The signed vector expression also exercises a layered material.
             */
            const auto n =
                graph_.VectorMath("NORMALIZE", graph_.Bevel(0.55f, 16, glm::vec3{-0.6f, 0, 0.8f}));
            const auto tint =
                graph_.Mix({0.4f, 0.7f, 0.9f}, {0.7f, 0.6f, 0.3f}, graph_.Facing(0.3f));
            const auto surface = graph_.DiffuseNode(tint, 0.f, n);
            const auto glow    = graph_.EmissionNode({0.1f, 0.1f, 0.1f});
            return graph_.Compile(graph_.MixShader(surface, glow, 0.2f));
        }
        if (i == 11) {
            control_ = graph_.Bevel(0.55f, 16, glm::vec3{0.6f, 0, 0.8f});
            return graph_.Diffuse({0.85f, 0.7f, 0.4f}, 0.f, control_);
        }
        return display(graph_.Bevel(0.55f, 16));
    }

    /**
     * @brief Change the radius, branch count and normal while retaining the geometry.
     * @param replace Build equivalent topology in a new pool when true.
     * @throws std::exception For failed publication.
     */
    void Edit(bool replace) {
        if (replace) {
            ShaderGraph other;
            const auto  n = other.Bevel(0.55f, 16, glm::vec3{0.6f, 0, 0.8f});
            receiver_->SetMaterial(other.Diffuse({0.85f, 0.7f, 0.4f}, 0.f, n));
            return;
        }
        graph_.Set(control_, "radius", 0.f);
        graph_.SetProperty(control_.first, "samples", 2);
        graph_.Set(control_, "normal", glm::vec3{-0.6f, 0, 0.8f});
        receiver_->SetMaterial(graph_.Compile());
    }

    /**
     * @brief Require the selected integration device and all requested path samples.
     * @param renderer Renderer with a fixed sampling budget.
     * @param samples Camera sample count per pixel.
     * @return Complete scene-linear trace with acceleration metadata.
     * @throws std::runtime_error For a missing path, failure or unexpected device.
     */
    TraceResult Render(Renderer& renderer, unsigned samples) {
        renderer.SetSize(kWidth, kHeight);
        renderer.SetSampling(samples, 0);
        auto frame = renderer.Render(scene_, camera_);
        if (!frame || !frame.device_ || frame.backend_ != renderer.options_.backend_ ||
            frame.gpu_integration_ != (frame.backend_ != TraceBackend::CPU) || frame.denoised_ ||
            frame.linear_pixels_.size() != kWidth * kHeight ||
            frame.sampling_.paths_ != kWidth * kHeight * samples) {
            throw std::runtime_error("Bevel integration failed " + frame.error_);
        }
        return frame;
    }
};

/**
 * @brief Confirm that a normal-only program updates, restores and reuses its raster pipeline.
 * @param grid Fixture with an editable final panel.
 * @param preview Explicit rasterizer in linear output mode.
 * @param output Binary stream receiving the original linear RGBA8 image.
 * @throws std::exception For a stale program, unexpected rebuild or invalid readback.
 */
void Preview(BevelGrid& grid, auto& preview, std::ofstream& output) {
    preview.UseLinearOutput();
    const auto frame  = preview.RenderToImage(grid.scene_, grid.camera_);
    const auto builds = preview.ForwardPipelineBuildCount();
    grid.Edit(false);
    const auto edited = preview.RenderToImage(grid.scene_, grid.camera_);
    grid.Edit(true);
    const auto     restored = preview.RenderToImage(grid.scene_, grid.camera_);
    constexpr auto kRed     = 4 * (60 * kWidth + 84);
    if (frame.pixels_.size() != kWidth * kHeight * 4 ||
        frame.pixels_.at(kRed) <= edited.pixels_.at(kRed) + 20 ||
        frame.pixels_ != restored.pixels_ || preview.ForwardPipelineBuildCount() != builds) {
        throw std::runtime_error("Bevel raster normal edit, restoration or PSO reuse failed");
    }
    output.write(reinterpret_cast<const char*>(frame.pixels_.data()), frame.pixels_.size());
}

/**
 * @brief Keep the editable pool alive across publications from short-lived random pools.
 */
class AnimatedNormal final {
public:

    /**
     * @brief Attach a panel to the scene and publish its initial editable graph.
     * @param scene Parent retaining the new mesh throughout playback.
     * @param plane Shared immutable grid geometry.
     * @param index Stable panel seed and grid position.
     * @throws std::exception If material publication or scene allocation fails.
     */
    void Attach(Scene& scene, const std::shared_ptr<PlaneGeometry>& plane, unsigned index) {
        plane_ = scene.CreateChild<Mesh>(plane, Build(index, offset_));
        plane_->position_.Set(float(index % 16) - 7.5f, 3.5f - float(index / 16), 0);
    }

    /**
     * @brief Alternate replacement pools with edits to the retained graph.
     * @param index Same seed used by Attach.
     * @param step Animation step in the inclusive range from zero through 59.
     * @pre Attach has completed.
     * @throws std::exception For an invalid edit or a rejected material.
     */
    void Edit(unsigned index, unsigned step) {
        if (step % 2 == 0) {
            AnimatedNormal fresh;
            plane_->SetMaterial(fresh.Build(index, -0.8f + 0.001f * step));
        } else {
            graph_.Set(tilt_, "c", offset_ + 0.002f * float(59 - step));
            plane_->SetMaterial(graph_.Compile());
        }
    }

private:

    /**
     * @brief Initial signed tilt restored by the final odd step.
     */
    static constexpr float offset_ = 0.15f;

    /**
     * @brief Own the initial material's editable tilt and the destination mesh.
     */
    ShaderGraph           graph_;
    ShaderLink            tilt_;
    std::shared_ptr<Mesh> plane_;

    /**
     * @brief Share UV components between a random chain and a signed horizontal tilt.
     * @param seed Stable graph identifier within the 16 by 8 grid.
     * @param offset Horizontal bias changing the direction of illumination.
     * @return Published diffuse surface safe to use after this pool expires.
     * @throws std::exception For a rejected connection or program.
     */
    MeshMaterial Build(unsigned seed, float offset) {
        std::minstd_rand random{seed + 3911u};
        const auto       uv        = graph_.SplitXyz(graph_.Uv());
        tilt_                      = graph_.Math("MULTIPLY_ADD", uv[0], 0.45f, offset);
        auto                 value = uv[1];
        constexpr std::array operations{"ADD", "MULTIPLY", "MAXIMUM", "MINIMUM", "SUBTRACT"};
        const unsigned       depth = 2 + random() % 7;
        for (unsigned i = 0; i < depth; ++i) {
            const auto op   = operations[random() % operations.size()];
            const auto link = uv[random() % 2];
            value           = graph_.Math(op, value, link);
        }
        const auto y      = graph_.Multiply(graph_.Math("SINE", value), 0.125f);
        const auto normal = graph_.VectorMath("NORMALIZE", graph_.Xyz(tilt_, y, 0.8f));
        const auto edge   = graph_.Bevel(graph_.Multiply(uv[0], 0.5f), 2 + random() % 127, normal);
        return graph_.Diffuse({0.85f, 0.7f, 0.4f}, 0.f, edge);
    }
};

/**
 * @brief Rebuild 128 pools per even frame and edit 128 existing graphs per odd frame.
 * @param renderer Required synchronous raster device.
 * @param directory Existing output folder for metrics and two linear control frames.
 * @throws std::exception For a stale panel, an invalid gradient or a pipeline rebuild.
 */
void PlayNormals(auto& renderer, const std::filesystem::path& directory) {
    Scene scene;
    scene.SetHighQualityRendering(true);
    scene.SetMsaaSamples(1);
    scene.SetSsaa({.samples_ = 1});
    scene.SetPostEffects({});
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    OrthographicCamera camera{-8, 8, 4, -4};
    camera.position_.Set(0, 0, 5);
    scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2.f)->position_.Set(0.8f, 0, 1.f);
    const auto                      plane = std::make_shared<PlaneGeometry>(1, 1);
    std::array<AnimatedNormal, 128> panels;
    for (unsigned i = 0; i < panels.size(); ++i) {
        panels[i].Attach(scene, plane, i);
    }
    const auto edit = [&](unsigned step) {
        for (unsigned i = 0; i < panels.size(); ++i) {
            panels[i].Edit(i, step);
        }
    };
    renderer.UseLinearOutput();
    const auto initial = renderer.RenderToImage(scene, camera);
    const auto builds  = renderer.ForwardPipelineBuildCount();
    edit(0);
    const auto changed = renderer.RenderToImage(scene, camera);
    for (unsigned i = 0; i < panels.size(); ++i) {
        const unsigned left   = 4 * ((90 * (i / 16) + 45) * 1280 + 80 * (i % 16) + 20);
        const auto     before = initial.pixels_.at(left);
        const auto     after  = changed.pixels_.at(left);
        if (before <= after + 20 || initial.pixels_.at(left + 160) <= before + 2 ||
            changed.pixels_.at(left + 160) <= after + 2) {
            throw std::runtime_error(
                "Stale or flat normal field in panel " + std::to_string(i) + " red " +
                std::to_string(before) + " -> " + std::to_string(after));
        }
    }
    MeasureMaterialPlayback(renderer, scene, camera, initial, builds, edit, directory);
    const auto save = [&](const auto& image, const char* name) {
        if (image.size_.width_ != 1280 || image.size_.height_ != 720 ||
            image.pixels_.size() != 1280 * 720 * 4) {
            throw std::runtime_error("Incomplete normal playback frame");
        }
        std::ofstream file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(directory / name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(image.pixels_.data()), image.pixels_.size());
        file.close();
    };
    save(initial, "initial.bin");
    save(changed, "changed.bin");
}

}

/**
 * @brief Measure graph publication, drawing and GPU completion together.
 * @param backend Required raster backend, automatic for Dawn.
 * @param dawn Select native WebGPU.
 * @param angle Optional GLES library directory.
 * @param directory Existing folder for the timing report and control readbacks.
 * @throws std::exception On invalid shading, stale programs or pipeline churn.
 */
void MeasureBevel(
    Backend                      backend,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory) {
    WithPlaybackRenderer(
        backend, dawn, angle, [&](auto& renderer) { PlayNormals(renderer, directory); });
}

/**
 * @brief Compare an analytic flat patch and signed rounded corners before and after edits.
 * @param trace Requested path device.
 * @throws std::exception On a sample limit, binding, geometry cache or orientation error.
 */
void CheckBevel(TraceBackend trace) {
    BevelGrid grid;
    for (const auto invalid : {1, 129}) {
        try {
            grid.graph_.SetProperty(grid.control_.first, "samples", invalid);
            throw std::runtime_error("Invalid Bevel sample count accepted");
        } catch (const std::invalid_argument&) {
        }
    }
    Renderer renderer;
    renderer.options_.backend_ = trace;
    const auto initial         = grid.Render(renderer, 16);
    const auto red             = [&](int i, int x) {
        float sum = 0;
        for (int y = 6; y < 18; ++y) {
            sum +=
                initial.linear_pixels_.at((kTile * (i / 4) + y) * kWidth + kTile * (i % 4) + x).r_;
        }
        return sum / 12.f;
    };
    if (!(std::abs(red(0, 20) - 0.5f) < 1.e-5f && std::abs(red(4, 20) - 0.5f) < 1.e-5f &&
          std::abs(red(5, 12) - 0.2f) < 1.e-5f && red(1, 3) < 0.4f && red(1, 20) > 0.6f &&
          red(9, 20) > red(9, 3) + 0.08f)) {
        throw std::runtime_error("Bevel signed normal, placement or diffuse edge regression");
    }
    grid.Edit(false);
    const auto edited = grid.Render(renderer, 16);
    grid.Edit(true);
    const auto    restored = grid.Render(renderer, 16);
    constexpr int kCenter  = 60 * kWidth + 84;
    const float   original = initial.linear_pixels_[kCenter].r_;
    if (!(original > edited.linear_pixels_[kCenter].r_ + 0.1f &&
          std::abs(original - restored.linear_pixels_[kCenter].r_) < 1.e-5f &&
          edited.acceleration_reused_ && restored.acceleration_reused_)) {
        throw std::runtime_error("Bevel edit or geometry reuse regression");
    }
}

/**
 * @brief Export a reproducible native image and the unchanged source material graphs.
 * @param backend Forward device, automatic for paths or Dawn.
 * @param trace Path device used for integration.
 * @param dawn Select native WebGPU rasterization.
 * @param angle Optional directory containing the GLES libraries.
 * @param directory Existing temporary directory for the scene and raw frames.
 * @throws std::exception For a missing device, incomplete output or serialization failure.
 */
void WriteBevelGrid(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory) {
    BevelGrid grid;
    Renderer  renderer;
    renderer.options_.backend_ = trace;
    renderer.SetSize(kWidth, kHeight);
    const unsigned samples = dawn || backend != Backend::AUTOMATIC ? 1u : 64u;
    renderer.SetSampling(samples, 0);
    auto scene = Detail::CaptureTraceScene(grid.scene_, grid.camera_, renderer.options_);
    Detail::PrepareTraceGeometry(scene, {});
    Detail::WritePacket(directory, scene, renderer.options_, nullptr, 1.f, &grid.scene_);
    std::ofstream output;
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output.open(directory / "native.bin", std::ios::binary);
    if (dawn) {
#if defined(NXR_RENDER_HAS_DAWN)
        WebGpuRenderer preview{kWidth, kHeight, 1};
        Preview(grid, preview, output);
#else
        throw std::runtime_error("Native WebGPU disabled");
#endif
    } else if (backend != Backend::AUTOMATIC) {
        RealtimeRenderer preview{
            kWidth, kHeight, {.backend_ = backend, .angle_library_directory_ = angle}
        };
        if (preview.GetBackend() != backend) {
            throw std::runtime_error("Unexpected Bevel raster device");
        }
        Preview(grid, preview, output);
    } else {
        const auto frame = grid.Render(renderer, samples);
        output.write(
            reinterpret_cast<const char*>(frame.linear_pixels_.data()),
            frame.linear_pixels_.size() * sizeof(Color));
    }
    output.close();
}

}

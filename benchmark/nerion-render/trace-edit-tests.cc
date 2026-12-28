/**
 * @file trace-edit-tests.cc
 * @brief Measure path integration across independent edits with fixed triangle positions.
 */

#include "trace-edit-tests.h"
#include "reference/packet.h"
#include "../../components/nerion-render/render.h"
#include "../../common/json/nlohmann/json.hpp"

#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::Test {

/**
 * @brief Record end-to-end frame costs including graph publication, capture and readback.
 * @param backend Explicit device used throughout the sequence.
 * @param directory Existing directory for the raw frames and recorded trials.
 * @param clear Release retained resources between submissions to measure a full rebuild.
 * @param size Output image dimensions.
 * @param samples Positive path count per pixel in each frame.
 * @param exportFrames Write the complete scene packets for independent Cycles replay.
 * @throws std::runtime_error For missing pixels, changed device or an unobserved edit.
 */
void MeasureTraceEdits(
    TraceBackend                 backend,
    const std::filesystem::path& directory,
    bool                         clear,
    PixelSize                    size,
    unsigned                     samples,
    bool                         exportFrames) {
    /*
     * Low samples expose geometry and material submission costs during interactive edits.
     * Keep the viewport, path count and all mesh positions fixed across the timed frames.
     */
    constexpr unsigned kFrames = 16;
    const auto         width   = size.width_;
    const auto         height  = size.height_;
    Renderer           renderer;
    renderer.SetSize(width, height);
    renderer.SetSampling(samples, 2);
    renderer.options_.backend_ = backend;
    Scene scene;
    scene.background_ = Color{0.035f, 0.045f, 0.07f};
    auto camera       = MakePerspectiveCamera(40, float(width) / height);
    camera.position_.Set(1.5f, 2.8f, 6.f);
    camera.LookAt(0, 0.8f, 0);
    const auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 3.f);
    light->position_.Set(-3, 5, 2);
    light->cast_shadow_ = true;

    /*
     * Reuse one dense mesh with three different placements so material uploads
     * and world-space acceleration construction have distinct costs.
     */
    ShaderGraph graph;
    const auto  paint    = graph.PrincipledNode(Color{0.8f, 0.12f, 0.02f}, 0.3f);
    const auto  original = graph.Compile(paint);
    ShaderGraph matte;
    const auto  floor =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(16, 16), matte.Principled(0.5f));
    floor->rotation_.x_    = -std::numbers::pi_v<float> / 2;
    floor->receive_shadow_ = true;
    const auto geometry    = std::make_shared<SphereGeometry>(0.8f, 128, 80);
    const auto subject     = scene.CreateChild<Mesh>(geometry, original);
    subject->position_.Set(0, 0.8f, 0.5f);
    subject->cast_shadow_ = true;
    for (const int side : {-1, 1}) {
        const auto object = scene.CreateChild<Mesh>(
            geometry,
            matte.Principled(
                side < 0 ? Color{0.1f, 0.4f, 0.17f} : Color{0.04f, 0.22f, 0.7f}, 0.5f));
        object->position_.Set(1.9f * side, 0.8f, 0);
        object->cast_shadow_ = true;
    }

    /*
     * Keep an unmodified frame for a final byte comparison. Persist every
     * edited frame outside the measured interval for cross-run verification.
     */
    const auto writePacket = [&](unsigned index) {
        if (exportFrames) {
            auto snapshot = Detail::CaptureTraceScene(scene, camera, renderer.options_);
            Detail::PrepareTraceGeometry(snapshot, {});
            const auto folder = directory / std::to_string(index);
            std::filesystem::create_directories(folder);
            Detail::WritePacket(folder, snapshot, renderer.options_);
        }
    };
    writePacket(0);
    using Clock        = std::chrono::steady_clock;
    const auto initial = Clock::now();
    const auto first   = renderer.Render(scene, camera);
    const auto warmup  = std::chrono::duration<double, std::milli>(Clock::now() - initial).count();
    if (!first || first.acceleration_reused_ || first.linear_pixels_.size() != width * height ||
        first.backend_ != backend) {
        throw std::runtime_error("Trace playback initialization failed " + first.error_);
    }
    std::ofstream pixels;
    pixels.exceptions(std::ios::badbit | std::ios::failbit);
    pixels.open(directory / "frames.bin", std::ios::binary);
    const auto           bytes = static_cast<std::size_t>(width) * height * sizeof(Color);
    constexpr std::array kEdits{"camera", "light", "material", "pool"};
    auto                 trials   = nlohmann::json::array();
    std::vector<Color>   previous = first.linear_pixels_;
    for (unsigned i = 0; i < kFrames; ++i) {
        const auto start = Clock::now();
        if (clear) {
            renderer.ClearCache();
        }
        const auto phase = i % 4;
        const auto cycle = float(i / 4 + 1);
        if (phase == 0) {
            camera.position_.Set(1.5f - 0.51f * cycle, 2.8f, 6.f);
            camera.LookAt(0, 0.8f, 0);
        } else if (phase == 1) {
            light->intensity_ = 3.f - 0.35f * cycle;
        } else if (phase == 2) {
            graph.Set(paint, "roughness", 0.15f * cycle);
            subject->SetMaterial(graph.Compile());
        } else {
            /*
             * The new publisher goes out of scope before submission. Its immutable
             * snapshot must replace all inputs even when the pool reuses IDs.
             */
            ShaderGraph replacement;
            subject->SetMaterial(replacement.Principled(Color{0.12f * cycle, 0.18f, 0.52f}, 0.25f));
        }
        auto       frame = renderer.Render(scene, camera);
        const auto ms    = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (!frame || frame.backend_ != backend || frame.acceleration_reused_ != !clear ||
            frame.gpu_integration_ != (backend != TraceBackend::CPU) ||
            frame.linear_pixels_.size() != width * height ||
            frame.sampling_.paths_ != static_cast<std::size_t>(width) * height * samples ||
            std::memcmp(previous.data(), frame.linear_pixels_.data(), bytes) == 0) {
            throw std::runtime_error(
                "Stale or invalid trace edit " + std::to_string(i) + " " + frame.error_);
        }
        writePacket(i + 1);
        pixels.write(reinterpret_cast<const char*>(frame.linear_pixels_.data()), bytes);
        trials.push_back({
            {  "edit",              kEdits[phase]},
            {"reused", frame.acceleration_reused_},
            {    "ms",                         ms}
        });
        previous = std::move(frame.linear_pixels_);
    }
    pixels.close();

    /*
     * Restoring all initial inputs must also restore every linear pixel.
     * A stale command buffer or reuse of accumulated samples is observable here.
     */
    camera.position_.Set(1.5f, 2.8f, 6.f);
    camera.LookAt(0, 0.8f, 0);
    light->intensity_ = 3.f;
    subject->SetMaterial(original);
    const auto restored = renderer.Render(scene, camera);
    if (!restored || restored.linear_pixels_.size() != width * height ||
        std::memcmp(first.linear_pixels_.data(), restored.linear_pixels_.data(), bytes) != 0) {
        throw std::runtime_error("Trace edits failed to restore the initial image");
    }
    std::ofstream log;
    log.exceptions(std::ios::badbit | std::ios::failbit);
    log.open(directory / "edits.json");
    log << nlohmann::json{
        {   "width",   width},
        {  "height",  height},
        { "samples", samples},
        { "bounces",       2},
        {   "clear",   clear},
        {"warmupMs",  warmup},
        {  "frames",  trials}
    };
}
}

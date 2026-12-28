/**
 * @file trace-performance.cc
 * @brief Time repeated Sr3D stills with one local change between submissions.
 */
#include "app/sr3d/components/module/dashboard/finish-material.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/light/directional.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/primitives.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/tracer/tracer.h"
#include "components/nerion/utils/write-png.h"

#include <chrono>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using namespace XOS::Nerion;
namespace App = XOS::Sr3d::Detail;
using Clock   = std::chrono::steady_clock;

/**
 * @brief Measure submission through first preview and completed frame independently.
 * @param scene Live scene to snapshot.
 * @param camera Current view.
 * @param options Requested path count, device and cache policy.
 * @return The complete still, including its actual execution device.
 */
TraceResult Render(const Scene& scene, const Camera& camera, TraceOptions options) {
    const auto start   = Clock::now();
    const auto elapsed = [&] {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    };
    double first = 0;
    {
        auto           done   = std::make_shared<std::promise<TraceResult>>();
        auto           result = done->get_future();
        TraceCallbacks callbacks;
        callbacks.progress_ = [&](const TraceProgress&) {
            if (!first) {
                first = elapsed();
            }
        };
        callbacks.complete_ = [done](TraceResult frame) {
            done->set_value_at_thread_exit(std::move(frame));
        };
        auto stop  = Tracer::RenderAsync(scene, camera, options, callbacks);
        auto frame = result.get();
        if (frame) {
            std::cout << ',' << (frame.gpu_integration_ ? "GPU" : "CPU") << ',' << first << ','
                      << elapsed() << ',' << frame.denoise_ms_ << std::endl;
            return frame;
        }
        throw std::runtime_error(frame.error_);
    }
}
}

/**
 * @brief Compare repeated captures of a dense stationary mesh and a small moving object.
 * @param argc Number of arguments.
 * @param argv Optional backend, number of runs, output folder and fhd switch.
 * @return Zero after reporting all requested timing rows.
 */
static int MeasureStartup(int argc, char** argv) {
    Scene              scene;
    OrthographicCamera camera{-1.6f, 1.6f, 1, -1};
    camera.position_.z_ = 5;
    auto sun            = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 2.f);
    sun->position_.Set(-1, 2, 3);
    App::FinishMaterial builder;
    auto                base = App::Recipe(App::FinishKind::STANDARD);
    auto ball = scene.CreateChild<Mesh>(Geometry::Sphere(.88f, 512, 256), builder.Build(base));
    auto prop = scene.CreateChild<Mesh>(Geometry::Sphere(.3f, 24, 12), builder.Build(base));
    ball->position_.x_ = -.4f;
    prop->position_.x_ = .9f;
    TraceOptions options;
    options.size_                  = {256, 160};
    options.samples_per_pixel_     = 16;
    options.progress_interval_spp_ = 1;
    options.preview_first_sample_  = true;
    options.max_bounces_           = 4;
    options.denoise_               = true;
    const std::string device       = argc > 1 ? argv[1] : "auto";
    if (device == "cpu") {
        options.backend_ = TraceBackend::CPU;
    }
    if (device == "compute") {
        options.backend_ = TraceBackend::METAL_COMPUTE;
    }
    if (device != "cold") {
        options.cache_ = Tracer::CreateCache();
    }
    options.require_gpu_integration_ = device != "cpu";
    if (argc > 4) {
        options.size_ = {1920, 1080};
    }
    const auto runs = argc > 2 ? std::stoi(argv[2]) : 4;
    std::cout << "run,change,backend,first_ms,total_ms,oidn_ms" << std::endl;
    for (int run = 0; run < runs; ++run) {
        auto step = [&](std::string name) {
            std::cout << run << ',' << name << std::flush;
            auto result = Render(scene, camera, options);
            if (!result.denoised_ || (device != "cpu" && !result.gpu_denoise_)) {
                throw std::runtime_error(result.denoise_error_);
            }
            if (argc > 3 && run == 1) {
                Detail::WritePng(
                    result.image_, std::filesystem::path(argv[3]) / (name + ".png"), true);
            }
        };
        ball->SetMaterial(builder.Build(base));
        camera.position_.x_ = 0;
        step("base");
        camera.position_.x_ = .09f;
        step("camera");
        prop->SetMaterial(builder.Build(App::Recipe(App::FinishKind::METAL, run % 2)));
        step("material");
        prop->position_.y_ = run % 2 ? .32f : -.32f;
        step("move");
        ball->SetMaterial(builder.Build(App::Recipe(App::FinishKind::CLAY, 3)));
        step("clay");
    }
    return 0;
}

/**
 * @brief Run the requested GPU regression and report the first failure.
 * @param argc Argument count.
 * @param argv Command-line arguments.
 * @return Nonzero on invalid input or a failed check.
 */
int main(int argc, char** argv) {
    try {
        return MeasureStartup(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}

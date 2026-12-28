/**
 * @file render-tests.cc
 * @brief Render the Sr3D preset matrix on a real graphics device with OIDN installed.
 */
#include "app/sr3d/components/module/dashboard/finish-material.h"
#include "app/sr3d/components/module/dashboard/light-source.h"
#include "app/sr3d/components/module/dashboard/render-quality.h"
#include "components/nerion/isolated.h"
#include "components/nerion/renderable/light-environment.h"
#include "components/nerion/renderable/light-gizmo.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/primitives.h"
#include "components/nerion/tracer/tracer.h"
#include "components/nerion/utils/write-png.h"
#include <chrono>
#include <fstream>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using namespace XOS::Nerion;
namespace App = XOS::Sr3d::Detail;

/** @brief Require the selected GPU to integrate every material, including extended lobes. */
TraceResult Trace(Scene& scene, Camera& camera, PixelSize size, unsigned spp, bool denoise) {
    TraceOptions options;
    options.size_                    = size;
    options.samples_per_pixel_       = spp;
    options.max_bounces_             = 5;
    options.denoise_                 = denoise;
    options.require_gpu_integration_ = true;
    auto done                        = std::make_shared<std::promise<TraceResult>>();
    auto future                      = done->get_future();
    auto stop   = Tracer::RenderAsync(scene, camera, options, [done](TraceResult r) {
        done->set_value_at_thread_exit(std::move(r));
    });
    auto result = future.get();
    if (!result || !result.gpu_integration_) {
        throw std::runtime_error("GPU integration failed: " + result.error_);
    }
    if (denoise && (!result.denoised_ || !result.denoise_guides_ || !result.gpu_denoise_)) {
        throw std::runtime_error("Missing guided GPU OIDN output: " + result.denoise_error_);
    }
    for (const auto& pixel : result.linear_pixels_) {
        if (!std::isfinite(pixel.r_ + pixel.g_ + pixel.b_)) {
            throw std::runtime_error("Non-finite radiance");
        }
    }
    return result;
}

/** @brief Compare three display channels, excluding alpha. */
double Rmse(const Image& a, const Image& b) {
    if (a.size_ != b.size_ || a.pixels_.size() != b.pixels_.size() || a.pixels_.empty()) {
        throw std::runtime_error("Invalid readback");
    }
    double square = 0;
    for (size_t i = 0; i < a.pixels_.size(); ++i) {
        if (i % 4 != 3) {
            const auto diff = int(a.pixels_[i]) - b.pixels_[i];
            square += diff * diff;
        }
    }
    return std::sqrt(square / (a.pixels_.size() / 4 * 3));
}

/** @brief Reject uniform images and uninitialized buffers. */
int Range(const Image& image) {
    int low = 255, high = 0;
    for (size_t i = 0; i < image.pixels_.size(); i += 4) {
        int value = (image.pixels_[i] + 2 * image.pixels_[i + 1] + image.pixels_[i + 2]) / 4;
        high      = std::max(high, value);
        low       = std::min(low, value);
    }
    if (high - low < 3) {
        throw std::runtime_error("No visible shading");
    }
    return high - low;
}
}

/** @brief A warm luminous sphere should light a separate diffuse receiver without analytic lamps.
 */
static void EmissionChart(const std::filesystem::path& dir) {
    using C = App::Channel;
    Scene scene;
    scene.background_ = Color{.003f, .004f, .008f, 1};
    OrthographicCamera camera{-2, 2, 1, -1};
    camera.position_.z_ = 5;
    Isolated renderer;
    renderer.UseDisplayOutput();
    MeshStandardMaterial matte;
    matte.color_          = {.58f, .58f, .58f, 1};
    matte.roughness_      = .8f;
    auto wall             = scene.CreateChild<Mesh>(Geometry::Plane(4, 2), matte);
    wall->receive_shadow_ = true;
    auto ball             = scene.CreateChild<Mesh>(Geometry::Sphere(.72f, 64, 32), matte);
    ball->position_.Set(.65f, 0, .73f);
    ball->cast_shadow_ = ball->receive_shadow_ = true;
    auto authored                              = App::Recipe(App::FinishKind::STANDARD);
    authored.Set(C::EMISSION, 0xff651f);
    authored.Set(C::EMISSION_POWER, 550);
    App::FinishMaterial builder;
    auto lamp = scene.CreateChild<Mesh>(Geometry::Sphere(.36f, 24, 16), builder.Build(authored));
    lamp->position_.Set(-.68f, .05f, .8f);
    constexpr PixelSize size{480, 240};
    const auto          red = [](const Image& frame, int x) {
        return int(frame.pixels_[4 * (frame.size_.width_ * 120 + x)]);
    };
    auto a = renderer.RenderToImage(scene, camera, size);
    App::RasterSettings settings;
    settings.msaa_ = 4;
    settings.shadows_ = true;
    App::SetRenderQuality(scene, false, 4, settings);
    if (scene.MsaaSamples() != 4 || !scene.shadows_enabled_ || scene.ScreenSpaceIndirectLight()) {
        throw std::runtime_error("Normal sampling and shadows");
    }
    settings.indirect_ = settings.contact_ = settings.reflections_ = false;
    settings.shadow_size_ = 2048;
    App::SetRenderQuality(scene, true, 4, settings);
    if (scene.MsaaSamples() != 1 || scene.shadow_map_size_ != 2048 ||
        scene.ScreenSpaceIndirectLight() || scene.ScreenSpaceAmbientOcclusion() ||
        scene.ScreenSpaceReflections()) {
        throw std::runtime_error("High quality overrides");
    }
    auto direct = renderer.RenderToImage(scene, camera, size);
    App::SetRenderQuality(scene, true);
    auto b = renderer.RenderToImage(scene, camera, size);
    if (red(b,260) <= red(direct,260)) {
        throw std::runtime_error("Indirect lighting toggle did not change the receiver");
    }
    auto c = Trace(scene, camera, size, 32, true).image_;
    Detail::WritePng(a, dir / "emit-normal.png", true);
    Detail::WritePng(b, dir / "emit-high.png", true);
    Detail::WritePng(c, dir / "emit-oidn.png", true);
    std::cout << "Emission receiver (red) " << red(a, 260) << " / " << red(b, 260) << " / "
              << red(c, 260) << std::endl;
    if (red(a, 158) < 100 || red(b, 158) < 100 || red(c, 158) < 100 || red(b, 260) < 12 ||
        red(c, 260) < 12) {
        throw std::runtime_error("Emission source or traced illumination missing");
    }
    auto image    = std::make_shared<App::FinishImage>();
    image->width_ = image->height_   = 1;
    image->rgba_                     = {0, 255, 0, 255};
    authored.maps_[int(C::EMISSION)] = {4, image};
    authored.Set(C::EMISSION, 0xffffff);
    lamp->SetMaterial(builder.Build(authored));
    auto textured = Trace(scene, camera, size, 4, false).image_;
    auto map      = renderer.RenderToImage(scene, camera, size);
    for (const auto* frame : {&map, &textured}) {
        if (red(*frame, 158) > 32 || frame->pixels_[4 * (size.width_ * 120 + 158) + 1] < 140) {
            throw std::runtime_error("Emissive texture was not applied");
        }
    }
}

/** @brief Reproduce the fixed, linear-light studio chart in benchmark/tracer/quality.py. */
static void EeveeChart(const std::filesystem::path& dir) {
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    App::SetRenderQuality(scene, true, 4.8f);
    OrthographicCamera camera{-2.4f, 2.4f, 1, -1};
    camera.position_.z_ = 5;
    auto sun            = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 2.f);
    sun->position_.Set(-1, 2, 3);
    App::FitShadow(*sun, 4.f);
    auto sphere = Geometry::Sphere(.68f, 128, 64);
    for (int i = 0; i < 3; ++i) {
        MeshStandardMaterial m;
        m.color_           = {.72f, .26f, .08f, 1};
        m.roughness_       = i == 0 ? .85f : .35f;
        m.metalness_       = i == 2 ? 1.f : 0.f;
        auto ball          = scene.CreateChild<Mesh>(sphere, m);
        ball->cast_shadow_ = ball->receive_shadow_ = true;
        ball->position_.x_                         = 1.55f * (i - 1);
    }
    Isolated renderer;
    renderer.SetOutputTransform({.srgb_ = true});
    auto image = renderer.RenderToImage(scene, camera, {384, 160});
    Detail::WritePng(image, dir / "studio.png", true);
    std::ofstream out(dir / "metal.rgba", std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.write(reinterpret_cast<const char*>(image.pixels_.data()), image.pixels_.size());
}

/**
 * @brief Validate the application material matrix and export the comparison charts.
 * @param argc Argument count including executable name.
 * @param argv Output directory after the executable.
 * @return Zero when the high quality and filtered comparisons pass.
 */
static int CheckMaterials(int argc, char** argv) {
    if (argc != 2) {
        throw std::invalid_argument("sr3d_render_tests OUTPUT_DIR");
    }
    const std::filesystem::path dir(argv[1]);
    std::filesystem::create_directories(dir);
    EeveeChart(dir);
    EmissionChart(dir);
    std::ofstream csv(dir / "matrix.csv");
    csv.exceptions(std::ios::badbit | std::ios::failbit);
    csv << "family,preset,light,normalRange,highRange,traceRange,normalHighRMSE,integrator,oidn,"
           "oidnMs,totalMs\n";
    Isolated renderer;
    renderer.UseDisplayOutput();
    std::cout << renderer.GetDriverName() << std::endl;
    Scene scene;
    scene.background_            = Color{.038f, .043f, .052f, 1};
    scene.environment_           = LightingMap(LightEnvironment::STUDIO);
    scene.environment_intensity_ = .46f;
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.z_        = 5;
    auto                sphere = Geometry::Sphere(.79f, 64, 32);
    App::FinishMaterial material;
    auto                model =
        scene.CreateChild<Mesh>(sphere, material.Build(App::Recipe(App::FinishKind::STANDARD)));
    model->cast_shadow_ = model->receive_shadow_ = true;
    int                 gpu = 0, count = 0;
    constexpr PixelSize size{64, 64};
    for (int k = 0; k < static_cast<int>(App::FinishKind::COUNT); ++k) {
        for (int p = 0; p < 4; ++p) {
            model->SetMaterial(material.Build(App::Recipe(static_cast<App::FinishKind>(k), p)));
            for (int i = 0; i < 4; ++i) {
                auto      start = std::chrono::steady_clock::now();
                App::Lamp lamp;
                lamp.kind_      = static_cast<App::Lamp::Kind>(i);
                lamp.distance_  = 3;
                lamp.azimuth_   = 135;
                lamp.elevation_ = 47;
                lamp.width_ = lamp.height_ = 2;
                LightGizmo light(App::LightUnits::Source(lamp));
                App::FitShadow(*light.Emitter(), lamp.distance_);
                scene.Add(light.Emitter());
                App::SetRenderQuality(scene, false);
                auto a = renderer.RenderToImage(scene, camera, size);
                App::SetRenderQuality(scene, true);
                auto b      = renderer.RenderToImage(scene, camera, size);
                auto result = Trace(scene, camera, size, 4, true);
                gpu += result.gpu_integration_;
                ++count;
                csv << k << ',' << p << ',' << i << ',' << Range(a) << ',' << Range(b) << ','
                    << Range(result.image_) << ',' << Rmse(a, b) << ','
                    << (result.gpu_integration_ ? "GPU" : "CPU") << ',' << result.denoise_device_
                    << ',' << result.denoise_ms_ << ','
                    << std::chrono::duration<double, std::milli>(
                           std::chrono::steady_clock::now() - start)
                           .count()
                    << std::endl;
                scene.Remove(*light.Emitter());
            }
        }
        std::cout << count << " cases, GPU " << gpu << ", CPU " << count - gpu << std::endl;
    }
    // Exercise combinations not represented by the stock presets, using the UI map builder.
    using C = App::Channel;
    for (int k = 0; k < static_cast<int>(App::FinishKind::COUNT); ++k) {
        auto mixed = App::Recipe(static_cast<App::FinishKind>(k));
        mixed.Set(C::METAL, 37);
        mixed.Set(C::ROUGH, 32);
        mixed.Set(C::COATED, 1);
        mixed.Set(C::COAT, 45);
        mixed.Set(C::COAT_ROUGH, 17);
        mixed.Set(C::GLAZE, 65);
        mixed.Set(C::GLAZE_ROUGH, 14);
        mixed.Set(C::TRANSMISSION, 54);
        mixed.Set(C::ANISOTROPY, 60);
        mixed.Set(C::DIRECTION, 29);
        mixed.Set(C::POROSITY, 35);
        mixed.Set(C::GRAIN, 42);
        mixed.Set(C::EMISSION, 0xff6012);
        mixed.Set(C::EMISSION_POWER, 9);
        mixed.Set(C::ROTATION, 24);
        for (const auto key :
             {C::COLOR,
              C::METAL,
              C::ROUGH,
              C::AO,
              C::COAT,
              C::COAT_ROUGH,
              C::GLAZE,
              C::GLAZE_ROUGH,
              C::TRANSMISSION,
              C::ANISOTROPY,
              C::EMISSION,
              k % 2 ? C::GRAIN : C::NORMAL}) {
            mixed.maps_[int(key)] = {2, {}};
        }
        model->SetMaterial(material.Build(mixed));
        Range(Trace(scene, camera, size, 4, true).image_);
    }
    std::cout << "Mixed mapped GPU materials passed: " << int(App::FinishKind::COUNT) << std::endl;
    model->Remove();
    App::Lamp lamp;
    lamp.kind_      = App::Lamp::AREA;
    lamp.distance_  = 5;
    lamp.azimuth_   = 135;
    lamp.elevation_ = 40;
    lamp.width_     = 3;
    lamp.height_    = 2;
    LightGizmo key(App::LightUnits::Source(lamp));
    App::FitShadow(*key.Emitter(), lamp.distance_);
    scene.Add(key.Emitter());
    OrthographicCamera chart{-2.8f, 2.8f, 1.9f, -1.9f};
    chart.position_.z_ = 5;
    for (int i = 0; i < 6; ++i) {
        auto m             = material.Build(App::Recipe(static_cast<App::FinishKind>(i), 0));
        auto mesh          = scene.CreateChild<Mesh>(sphere, m);
        mesh->cast_shadow_ = mesh->receive_shadow_ = true;
        mesh->position_.Set((i % 3 - 1) * 1.78f, i < 3 ? .87f : -.87f, 0);
    }
    constexpr PixelSize full{560, 380};
    App::SetRenderQuality(scene, false);
    auto normal = renderer.RenderToImage(scene, chart, full);
    Detail::WritePng(normal, dir / "normal.png", true);
    App::SetRenderQuality(scene, true);
    auto high = renderer.RenderToImage(scene, chart, full);
    Detail::WritePng(high, dir / "high.png", true);
    auto raw = Trace(scene, chart, full, 8, false).image_;
    Detail::WritePng(raw, dir / "raw.png", true);
    auto clean = Trace(scene, chart, full, 8, true).image_;
    Detail::WritePng(clean, dir / "oidn.png", true);
    auto reference = Trace(scene, chart, full, 128, false).image_;
    Detail::WritePng(reference, dir / "reference.png", true);
    std::cout << "Normal vs high RMSE " << Rmse(normal, high) << ", raw 8 vs 128 "
              << Rmse(raw, reference) << ", OIDN 8 vs 128 " << Rmse(clean, reference) << std::endl;
    return Rmse(normal, high) > 0 && Rmse(clean, reference) < Rmse(raw, reference) ? 0 : 1;
}

/**
 * @brief Run the requested GPU regression and report the first failure.
 * @param argc Argument count.
 * @param argv Command-line arguments.
 * @return Nonzero on invalid input or a failed check.
 */
int main(int argc, char** argv) {
    try {
        return CheckMaterials(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}

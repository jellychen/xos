/**
 * @file main.mm
 * @brief Exercises the SDK through a separate desktop GLFW test host.
 */

#include "nerion/platform/apple/surface.h"
#include "nerion/isolated.h"
#include "nerion/postprocess/color-lut.h"
#include "nerion/asset/model/loader.h"
#include "../../../components/nerion/renderable/gaussian-splats.h"
#include "nerion/animation/mixer.h"
#include "nerion/scene/light/ambient.h"
#include "nerion/scene/light/directional.h"
#include "dragon-gallery.h"
#include "dragon-scene.h"
#include "fatline-showcase.h"
#include "fatline-spatial.h"
#include "frame-pacer.h"
#include "frosted-glass-scene.h"
#include "indirect-light-scene.h"
#include "model-orbit.h"
#include "point-showcase.h"
#include "morph-showcase.h"
#include "wide-line-workload.h"

#if defined(NXR_HAS_BULLET)
#include "physics-scene.h"
#endif

#if defined(NXR_HAS_SKIA)
#include "samba-showcase.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#endif

#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#import <QuartzCore/CAMetalLayer.h>

#include <charconv>
#include <algorithm>
#include <array>
#include <ctime>
#include <exception>
#include <iostream>
#include <limits>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

/**
 * @brief RAII fixture for the desktop test dependency. The SDK itself receives only a native
 * surface.
 */
struct GlfwSession {
    /**
     * @brief Initializes GLFW for the lifetime of the desktop sample.
     */
    GlfwSession() {
        if (!glfwInit()) {
            throw std::runtime_error("GLFW initialization failed");
        }
    }

    /**
     * @brief Terminates GLFW after its desktop resources have been released.
     */
    ~GlfwSession() {
        glfwTerminate();
    }
};

/**
 * @brief Input state borrowed by the native window callbacks.
 */
class PreviewWindowInput final {
public:

    /**
     * @brief Retrieve the state installed by Run before registering callbacks.
     * @param window Native window where the input event occurred.
     * @return The state borrowed by this window.
     */
    static PreviewWindowInput& From(GLFWwindow* window) noexcept {
        return *static_cast<PreviewWindowInput*>(glfwGetWindowUserPointer(window));
    }

    /**
     * @brief Request a draw and extend the short preview period while the camera moves.
     */
    void CameraMoved() noexcept {
        dirty_ = true;
        if (preview_cloud_) {
            preview_until_ = glfwGetTime() + 0.12;
        }
    }

    /**
     * @brief Request one full-resolution draw after the last interactive update.
     */
    void Settle() noexcept {
        if (preview_until_ > 0) {
            preview_until_ = 0;
            dirty_ = true;
        }
    }

    /**
     * @brief Whether the presentation needs a new frame.
     */
    bool dirty_{true};

    /**
     * @brief Whether the next frame should switch the Scene's quality preset.
     */
    bool toggle_quality_{};

    /**
     * @brief Whether Home should restore the fit for the current window size.
     */
    bool frame_model_{};

    /**
     * @brief Orbit controls used by directly imported model previews.
     */
    std::optional<XOS::Nerion::sample::ModelOrbit> orbit_;

    /**
     * @brief Full and reduced-density nodes share the same imported group and camera.
     */
    std::shared_ptr<XOS::Nerion::GaussianSplats> full_cloud_;
    std::shared_ptr<XOS::Nerion::GaussianSplats> preview_cloud_;

    /**
     * @brief Time of the next native-resolution update after the last pointer motion.
     */
    double preview_until_{};
};

/**
 * @brief Mark a static window dirty when the host requests a refresh.
 * @param window Native GLFW window associated with the input or rendering callback.
 */
void OnWindowRefresh(GLFWwindow* window) {
    PreviewWindowInput::From(window).dirty_ = true;
}

/**
 * @brief Mark the scene dirty when the framebuffer extent changes.
 * @param window Native GLFW window associated with the input or rendering callback.
 */
void OnFramebufferSize(GLFWwindow* window, int, int) {
    OnWindowRefresh(window);
}

/**
 * @brief Mark the scene dirty when moving the window between display scales.
 * @param window Native GLFW window associated with the input or rendering callback.
 */
void OnContentScale(GLFWwindow* window, float, float) {
    OnWindowRefresh(window);
}

/**
 * @brief Report steady-state frame timing and a GPU execution estimate for the tested window.
 * @param samples Completed native GPU command durations in milliseconds.
 * @param submissions Wall time spent in successful Render calls, in milliseconds.
 * @param frames Successfully submitted frames during the measurement interval.
 * @param seconds Wall time of the measurement interval.
 * @param cpuSeconds Process CPU time of the same interval, across all threads.
 * @param size Physical render resolution used by the host.
 */
void ReportGpuProfile(
    std::vector<float>& samples,
    std::vector<double>& submissions,
    unsigned            frames,
    double              seconds,
    double              cpuSeconds,
    XOS::Nerion::PixelSize      size) {
    const auto fps = frames / seconds;
    std::cout << "Framebuffer " << size.width_ << 'x' << size.height_ << ", " << fps
              << " frames/s\n";
    std::cout << "Process CPU " << 100 * cpuSeconds / seconds << "% (one core = 100%)\n";
    if (!submissions.empty()) {
        std::ranges::sort(submissions);
        std::cout << "Render submission including present wait, p50 "
                  << submissions[submissions.size() / 2] << " ms\n";
    }
    if (samples.empty()) {
        std::cout << "GPU timestamp samples unavailable\n";
        return;
    }
    std::ranges::sort(samples);
    const auto mean = std::accumulate(samples.begin(), samples.end(), 0.0) / samples.size();
    const auto p95  = samples[(samples.size() - 1) * 95 / 100];
    std::cout << "GPU " << samples.size() << " samples, mean " << mean << " ms, p50 "
              << samples[samples.size() / 2] << " ms, p95 " << p95
              << " ms, estimated frame GPU duty " << mean * fps / 10 << "%\n";
}

/**
 * @brief Resolve the viewer's public names for the built-in output curves.
 * @param name Value passed to --tone-mapping.
 * @return Matching output operator.
 * @throws std::invalid_argument When the name does not identify a built-in curve.
 */
XOS::Nerion::ToneMapping ParseToneMapping(std::string_view name) {
    using XOS::Nerion::ToneMapping;

    // Match names before creating a GPU device so invalid preview options fail immediately.
    constexpr std::array kCurves{
        std::pair{    "none",        ToneMapping::NONE},
        std::pair{  "linear",      ToneMapping::LINEAR},
        std::pair{"reinhard",    ToneMapping::REINHARD},
        std::pair{  "cineon",      ToneMapping::CINEON},
        std::pair{    "aces", ToneMapping::ACES_FILMIC},
        std::pair{     "agx",         ToneMapping::AGX},
        std::pair{ "neutral",     ToneMapping::NEUTRAL}
    };
    const auto curve =
        std::ranges::find_if(kCurves, [name](const auto& entry) { return entry.first == name; });
    if (curve == kCurves.end()) {
        throw std::invalid_argument("Unknown tone-mapping curve: " + std::string{name});
    }
    return curve->second;
}

/**
 * @brief Parse test options, wrap the GLFW window's Apple layer and drive the public renderer per
 * frame.
 * @param argc Number of command-line arguments.
 * @param argv Command-line arguments including the program name.
 */
void Run(int argc, char** argv) {
    using XOS::Nerion::RenderQuality;

    // Device configuration supplied by the viewer flags.
    XOS::Nerion::IsolatedOptions options;
    // Stop after this many successful submissions. Zero runs interactively.
    unsigned frameLimit{};
    // Maximum preview rate and target GPU share. Zero disables the respective constraint.
    unsigned frameRate = 60;
    unsigned gpuBudget = 30;
    unsigned cpuBudget = 30;
    // Keep the legacy one-core scale when a caller supplies an explicit CPU budget.
    bool     cpuBudgetSpecified = false;
    // Replay moving camera poses for native presentation profiling.
    std::optional<float> orbitProfileScale;
    bool     profile   = false;
    // Present the same million-segment fixture used by the synchronous comparison.
    bool profileWideLines = false;
    bool profileWideLineDashes = false;
    // Deterministic sprite count for the point cloud sample, zero for other scenes.
    unsigned pointCount{};
    // Optional local model and animation name supplied by the test host.
    std::filesystem::path modelPath;
    std::string_view      clipName;
    std::filesystem::path environmentPath;
    std::filesystem::path morphPath;
    bool                  useEnvironment = true;
    // Optional display-space color grade and input orientation for image strips.
    std::filesystem::path lutPath;
    float                 lutIntensity = 1;
    bool                  lutFlip      = false;
    // Print the displayed composition through the optional RGB screen.
    bool enableHalftone = false;
    // Preview timed bursts or continuous strong glitch on the displayed composition.
    std::optional<XOS::Nerion::GlitchOptions> glitch;
    // An explicit curve overrides the selected example's default output transform.
    std::optional<XOS::Nerion::ToneMapping> toneMapping;
    // Select the glass dragon framing and retain the option to inspect its opaque baseline.
    bool                dragon           = false;
    // Open the lit exhibit built from the same asset and SceneView as the PNG capture.
    bool                dragonGallery    = false;
    bool                glass            = true;
    bool                frostedGlass     = false;
    bool                fatlineShowcase  = false;
    bool                fatlineFlat      = false;
    bool                fatlineWorld     = false;
    bool                fatlineDashed    = false;
    bool                fatlineOverhead  = false;
    bool                indirectDemo     = false;
    // The indirect-light demo starts in high quality unless the host overrides it.
    std::optional<RenderQuality> quality;
    bool                enableGi         = true;
    bool                enableAo         = true;
    bool                enableSsr        = true;
    unsigned            screenDownsample = 2;
    std::optional<bool> enableFxaa;
    // Geometry samples requested for the 3D SceneView.
    std::optional<unsigned> msaaSamples;
    // Jittered scene renders requested for the 3D SceneView.
    unsigned ssaaSamples = 1;
    // Apply SMAA to the composed linear image before converting for display.
    bool                enableSmaa       = false;
    // Optional temporal trail on the 3D View, independent of the HUD.
    std::optional<float> afterimage;
    // Focus distance in scene units for the 3D View's depth-of-field pass.
    std::optional<float> bokehFocus;
    // Add multi-scale HDR bloom only to the 3D layer.
    bool                unrealBloom      = false;
    bool                previewDepth    = false;
    bool                simulatePhysics = false;
    // Draw an optional Ganesh overlay for testing a shared presentation frame.
    bool skiaHud = false;
    // Select a full Skia stage with the Michelle animation between two Skia Views.
    bool sambaShowcase = false;
    // Exercise presentation and resize without committing scene draws.
    bool  emptyScene       = false;
    bool  checkSurfaceSize = false;
    std::optional<float> outputExposure;
    for (int i = 1; i < argc; ++i) {
        // Current command-line option.
        const std::string_view argument = argv[i];
        if (argument == "--backend=metal") {
            options.backend_ = XOS::Nerion::Backend::METAL;
        } else if (argument == "--backend=gles") {
            options.backend_ = XOS::Nerion::Backend::GLES;
        } else if (argument == "--backend=vulkan") {
            options.backend_ = XOS::Nerion::Backend::VULKAN;
        } else if (argument.starts_with("--points=")) {
            const auto value = argument.substr(9);
            const auto result = std::from_chars(value.data(), value.data() + value.size(), pointCount);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
                pointCount == 0 || pointCount > unsigned(std::numeric_limits<int>::max())) {
                throw std::invalid_argument("Invalid point count");
            }
        } else if (argument.starts_with("--angle-dir=")) {
            options.angle_library_directory_ = argument.substr(12);
        } else if (argument == "--gles-linked") {
            options.gles_binding_ = XOS::Nerion::GlesBinding::LINKED;
        } else if (argument == "--gles-dynamic") {
            options.gles_binding_ = XOS::Nerion::GlesBinding::DYNAMIC;
        } else if (argument.starts_with("--model=")) {
            modelPath = argument.substr(8);
        } else if (argument == "--morph-demo") {
            morphPath = std::filesystem::path{NXR_DESKTOP_ASSETS} / "RobotExpressive.glb";
        } else if (argument == "--facecap-demo") {
            morphPath = XOS::Nerion::sample::MorphShowcase::FaceCapPath(NXR_DESKTOP_ASSETS);
        } else if (argument.starts_with("--morph-demo=")) {
            morphPath = argument.substr(13);
        } else if (argument.starts_with("--samba-skia=")) {
            modelPath     = argument.substr(13);
            sambaShowcase = true;
            skiaHud       = true;
        } else if (argument.starts_with("--dragon-gallery=")) {
            modelPath     = argument.substr(std::string_view{"--dragon-gallery="}.size());
            dragonGallery = true;
        } else if (argument.starts_with("--dragon=")) {
            modelPath = argument.substr(9);
            dragon    = true;
        } else if (argument == "--opaque") {
            glass = false;
        } else if (argument == "--frosted-glass") {
            frostedGlass = true;
        } else if (argument == "--fatline") {
            fatlineShowcase = true;
        } else if (argument == "--fatline-flat") {
            fatlineFlat = true;
        } else if (argument == "--fatline-world") {
            fatlineShowcase = fatlineWorld = true;
        } else if (argument == "--fatline-dashed") {
            fatlineShowcase = fatlineDashed = true;
        } else if (argument == "--fatline-overhead") {
            fatlineShowcase = fatlineOverhead = true;
        } else if (argument == "--indirect-light") {
            indirectDemo = true;
        } else if (argument == "--quality=high" || argument == "--high-quality") {
            quality = RenderQuality::HIGH;
        } else if (argument == "--quality=normal" || argument == "--no-high-quality") {
            quality = RenderQuality::NORMAL;
        } else if (argument.starts_with("--quality=")) {
            throw std::invalid_argument("Specify --quality=normal or --quality=high");
        } else if (argument == "--no-gi") {
            enableGi = false;
        } else if (argument == "--no-ao") {
            enableAo = false;
        } else if (argument == "--no-ssr") {
            enableSsr = false;
        } else if (argument == "--quarter-resolution") {
            screenDownsample = 4;
        } else if (argument == "--fxaa") {
            enableFxaa = true;
        } else if (argument.starts_with("--ssaa=")) {
            const auto value = argument.substr(7);
            const auto result =
                std::from_chars(value.data(), value.data() + value.size(), ssaaSamples);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
                throw std::invalid_argument("SSAA samples must be 1, 2, 4, 8, 16 or 32");
            }
        } else if (argument.starts_with("--msaa=")) {
            const auto value = argument.substr(7);
            unsigned   samples{};
            const auto result =
                std::from_chars(value.data(), value.data() + value.size(), samples);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
                throw std::invalid_argument("MSAA samples must be 1, 2, 4 or 8");
            }
            msaaSamples = samples;
        } else if (argument == "--smaa") {
            enableSmaa = true;
        } else if (argument == "--halftone") {
            enableHalftone = true;
        } else if (argument == "--glitch" || argument == "--glitch-wild") {
            glitch = XOS::Nerion::GlitchOptions{.go_wild_ = argument == "--glitch-wild"};
        } else if (argument.starts_with("--lut=")) {
            lutPath = argument.substr(6);
        } else if (argument.starts_with("--lut-intensity=")) {
            lutIntensity = std::stof(std::string{argument.substr(16)});
        } else if (argument == "--lut-flip") {
            lutFlip = true;
        } else if (argument == "--no-fxaa") {
            enableFxaa = false;
        } else if (argument == "--afterimage") {
            afterimage = 0.96f;
        } else if (argument.starts_with("--afterimage=")) {
            afterimage = std::stof(std::string{argument.substr(13)});
        } else if (argument.starts_with("--bokeh=")) {
            bokehFocus = std::stof(std::string{argument.substr(8)});
        } else if (argument == "--unreal-bloom") {
            unrealBloom = true;
        } else if (argument == "--depth") {
            previewDepth = true;
        } else if (argument == "--physics") {
            simulatePhysics = true;
        } else if (argument == "--skia-hud") {
            skiaHud = true;
        } else if (argument == "--empty") {
            emptyScene = true;
        } else if (argument == "--check-surface-size") {
            checkSurfaceSize = true;
        } else if (argument == "--profile") {
            profile = true;
        } else if (argument == "--profile-wide-lines" || argument == "--profile-wide-lines-dashed") {
            profile = profileWideLines = true;
            profileWideLineDashes = argument.ends_with("-dashed");
        } else if (argument == "--profile-orbit=full" || argument == "--profile-orbit=half") {
            orbitProfileScale = argument.ends_with("half") ? 0.5f : 1.0f;
            profile = true;
        } else if (argument.starts_with("--fps=")) {
            const auto value = argument.substr(6);
            const auto result =
                std::from_chars(value.data(), value.data() + value.size(), frameRate);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
                frameRate > 240) {
                throw std::invalid_argument("Frame rate must be between 0 and 240");
            }
        } else if (argument.starts_with("--gpu-budget=") || argument.starts_with("--cpu-budget=")) {
            const bool cpuOption = argument.starts_with("--cpu");
            auto&      budget = cpuOption ? cpuBudget : gpuBudget;
            cpuBudgetSpecified |= cpuOption;
            const auto value  = argument.substr(13);
            const auto result = std::from_chars(value.data(), value.data() + value.size(), budget);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
                budget > 100) {
                throw std::invalid_argument(
                    "CPU and GPU budgets must be percentages between 0 and 100");
            }
        } else if (argument.starts_with("--clip=")) {
            clipName = argument.substr(7);
        } else if (argument.starts_with("--environment=")) {
            environmentPath = argument.substr(14);
        } else if (argument == "--no-ibl") {
            useEnvironment = false;
        } else if (argument == "--no-tone-mapping") {
            toneMapping = XOS::Nerion::ToneMapping::NONE;
        } else if (argument.starts_with("--tone-mapping=")) {
            toneMapping = ParseToneMapping(argument.substr(15));
        } else if (argument.starts_with("--exposure=")) {
            outputExposure = std::stof(std::string{argument.substr(11)});
        } else if (argument.starts_with("--frames=")) {
            // Decimal frame limit without the option prefix.
            const auto value = argument.substr(9);
            // Parser result used to reject partial values.
            const auto result =
                std::from_chars(value.data(), value.data() + value.size(), frameLimit);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
                throw std::invalid_argument("Invalid frame count");
            }
        } else {
            throw std::invalid_argument("Unknown viewer option: " + std::string{argument});
        }
    }
    // Match the gallery capture's exposure when the host did not request a different value.
    const float exposure = outputExposure.value_or(dragonGallery ? 0.95f : 1.0f);
    options.enable_gpu_timing_ = profile || gpuBudget > 0;
    if (profile && frameLimit == 0) {
        frameLimit = 360;
    }
    if (checkSurfaceSize) {
        frameLimit = std::max(frameLimit, 24u);
    }

    // Keep the state alive until after the native window and its callbacks are gone.
    PreviewWindowInput input;
    bool& dirty = input.dirty_;
    // Opens the test window system and outlives the native window.
    GlfwSession glfw;
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
    glfwWindowHint(GLFW_TRANSPARENT_FRAMEBUFFER, GLFW_TRUE);
    const auto windowSize = profileWideLines ? XOS::Nerion::sample::kWideLineWorkloadSize
                                            : XOS::Nerion::PixelSize{960, 640};
    if (profileWideLines) {
        // Keep the measurement extent fixed once the window has been fitted to the display.
        glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
    }
    // Window owner that outlives the attached renderer.
    std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(windowSize.width_, windowSize.height_, "Nerion", nullptr, nullptr),
        glfwDestroyWindow);
    if (!window) {
        throw std::runtime_error("Could not create the test window");
    }
    if (profileWideLines) {
        // Cocoa reports the backing pixel extent even when GLFW owns no graphics context.
        // Adjust the window's size in points so the drawable matches the offscreen fixture.
        XOS::Nerion::PixelSize points;
        XOS::Nerion::PixelSize pixels;
        glfwGetWindowSize(window.get(), &points.width_, &points.height_);
        glfwGetFramebufferSize(window.get(), &pixels.width_, &pixels.height_);
        if (pixels.width_ > 0 && pixels.height_ > 0 && pixels != windowSize) {
            glfwSetWindowSize(window.get(),
                (windowSize.width_ * points.width_ + pixels.width_ / 2) / pixels.width_,
                (windowSize.height_ * points.height_ + pixels.height_ / 2) / pixels.height_);
        }
    }

    // Native view provided by GLFW's Cocoa window.
    NSWindow* nativeWindow       = glfwGetCocoaWindow(window.get());
    nativeWindow.opaque          = NO;
    nativeWindow.backgroundColor = NSColor.clearColor;
    nativeWindow.hasShadow       = NO;
    NSView* content              = nativeWindow.contentView;
    content.wantsLayer = YES;
    // Presentation layer used by the selected graphics adapter.
    CAMetalLayer* layer = [CAMetalLayer layer];
    layer.opaque        = NO;
    content.layer       = layer;
    if (options.backend_ == XOS::Nerion::Backend::VULKAN) {
        layer.delegate = (id<CALayerDelegate>)content;
    }
    // SDK instance that receives the native presentation layer.
    options.transparent_background_ = true;
    XOS::Nerion::Isolated renderer{
        XOS::Nerion::AppleLayerSurface((__bridge void*)layer).WithCompositorAlpha(), options};
    if (const auto driver = renderer.GetDriverName(); !driver.empty()) {
        std::cout << "Driver " << driver << std::endl;
    }

    // Scene rendered below the HUD.
    XOS::Nerion::Scene scene;
    scene.SetSsaa({.samples_ = ssaaSamples});
    const bool fxaa =
        enableFxaa.value_or(!enableSmaa && ((indirectDemo && !emptyScene) || !morphPath.empty()));
    std::vector<XOS::Nerion::PostEffect> frameEffects;
    if (enableSmaa) {
        frameEffects.push_back(XOS::Nerion::PostEffect::SMAA);
        frameEffects.push_back(XOS::Nerion::PostEffect::OUTPUT);
    }
    if (fxaa) {
        // Use display-space luma so thin silhouettes get stable filtering even near HDR emitters.
        frameEffects.push_back(XOS::Nerion::PostEffect::FXAA);
    }
    if (!lutPath.empty()) {
        frameEffects.push_back(XOS::Nerion::PostEffect::Lut(XOS::Nerion::ColorLut::Load(lutPath, lutFlip), lutIntensity));
    }
    if (enableHalftone) {
        frameEffects.push_back(XOS::Nerion::PostEffect::Halftone());
    }
    if (glitch) {
        frameEffects.push_back(XOS::Nerion::PostEffect::Glitch(*glitch));
    }
    if (!frameEffects.empty()) {
        renderer.SetPostEffects(frameEffects);
    }
    // Default camera aimed at the cube's center.
    XOS::Nerion::PerspectiveCamera                    camera;
    auto wideLineCamera = XOS::Nerion::sample::WideLineWorkloadCamera();
    XOS::Nerion::AnimationMixer                       mixer;
    std::optional<XOS::Nerion::sample::MorphShowcase> face;
    std::optional<XOS::Nerion::sample::FatlineSpatialShowcase> fatline;
    // Shared textured mesh animated by the sample.
    std::shared_ptr<XOS::Nerion::Mesh> mesh;
    std::shared_ptr<XOS::Nerion::Points> points;
    std::shared_ptr<XOS::Nerion::Line2> profileLines;
    if (profileWideLines) {
        profileLines = XOS::Nerion::sample::AddWideLineWorkload(
            scene, XOS::Nerion::sample::kWideLineWorkloadCount, false);
        profileLines->material_.dashed_ = profileWideLineDashes;
        glfwSetWindowTitle(window.get(), "Nerion · 1,000,000 wide lines");
    } else if (fatlineShowcase) {
        fatline.emplace(scene);
        camera = XOS::Nerion::PerspectiveCamera{40};
        fatline->Orbit(camera, fatlineOverhead ? -36 : 0, fatlineOverhead ? 66 : 0);
        if (fatlineWorld) {
            fatline->ToggleWorldUnits();
        }
        if (fatlineDashed) {
            fatline->ToggleDashes();
        }
        renderer.SetClearColor({0.006f, 0.012f, 0.022f, 1});
        renderer.SetOutputTransform({.srgb_ = true});
        glfwSetWindowTitle(window.get(), "Nerion FatLine 3D — 拖动旋转 · W 线宽单位 · D 实线／虚线");
        glfwFocusWindow(window.get());
    } else if (fatlineFlat) {
        camera = XOS::Nerion::sample::ConfigureFatlineShowcase(scene);
        renderer.SetClearColor({0.006f, 0.012f, 0.022f, 1});
        renderer.SetOutputTransform({.srgb_ = true});
        glfwSetWindowTitle(window.get(), "Nerion FatLine — 左：原始覆盖   右：单采样抗锯齿");
        glfwFocusWindow(window.get());
    } else if (pointCount) {
        points = XOS::Nerion::sample::MakePointShowcase(pointCount);
        scene.Add(points);
        glfwSetWindowTitle(window.get(), "Nerion — Point Cloud");
        std::cout << "Point instances " << pointCount << ", immutable geometry "
                  << points->GetGeometry()->PointVertices().size_bytes() << " bytes\n";
    } else if (!morphPath.empty()) {
        face.emplace(scene, morphPath);
        camera = face->Camera();
        renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 1, true});
        glfwSetInputMode(window.get(), GLFW_STICKY_KEYS, GLFW_TRUE);
        glfwFocusWindow(window.get());
        std::cout << "Face morph · 1 Neutral · 2 Angry · 3 Surprised · 4 Sad"
                  << (face->HasRecording() ? " · 5 Recorded" : "") << " · Space auto play\n";
    } else if (sambaShowcase) {
#if defined(NXR_HAS_SKIA)
        camera   = XOS::Nerion::sample::ConfigureSamba(scene, mixer, modelPath);
        clipName = "SambaDance";
        renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 1, true});
        glfwSetWindowTitle(window.get(), "Michelle — Samba Dance · Nerion");
        glfwFocusWindow(window.get());
#else
        throw std::logic_error("--samba-skia requires a Skia-enabled build");
#endif
    } else if (!emptyScene && simulatePhysics) {
#if defined(NXR_HAS_BULLET)
        camera = XOS::Nerion::sample::ConfigurePhysicsScene(scene);
        renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, exposure, true});
        glfwSetWindowTitle(window.get(), "Nerion — Bullet");
#else
        throw std::logic_error("--physics requires a Bullet-enabled renderer build");
#endif
    } else if (!emptyScene && frostedGlass) {
        camera = XOS::Nerion::sample::ConfigureFrostedGlass(scene);
        renderer.SetOutputTransform({.srgb_ = true, .linear_hdr_ = true});
        glfwSetWindowTitle(window.get(), "Nerion — Frosted Glass");
    } else if (!emptyScene && indirectDemo) {
        camera = XOS::Nerion::sample::ConfigureIndirectLight(scene);
        renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, exposure, true});
    } else if (!emptyScene && dragonGallery) {
        camera = XOS::Nerion::sample::ConfigureDragonGallery(scene, modelPath);
        renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, exposure, true});
        if (!useEnvironment) {
            scene.environment_.reset();
        } else if (!environmentPath.empty()) {
            scene.environment_ = XOS::Nerion::Environment::LoadHdr(environmentPath);
        }
        glfwSetWindowTitle(window.get(), "Nerion — Dragon Gallery");
        glfwFocusWindow(window.get());
        std::cout << "Loaded Dragon Gallery" << std::endl;
    } else if (!emptyScene && modelPath.empty()) {
        mesh = std::make_shared<XOS::Nerion::Mesh>(
            XOS::Nerion::Geometry::Box(),
            XOS::Nerion::MeshBasicMaterial{
                {0.36f, 0.83f, 0.96f, 1},
                XOS::Nerion::Texture::Checkerboard()
        });
        mesh->scale_.Set(1.6f, 1.6f, 1.6f);
        scene.Add(mesh);
        if (unrealBloom) {
            renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, exposure, true});
        }
    } else if (!emptyScene && dragon) {
        camera            = XOS::Nerion::sample::ConfigureDragon(scene, modelPath, glass);
        scene.background_ = XOS::Nerion::sample::dragonBackground;
        renderer.SetClearColor(XOS::Nerion::sample::dragonBackground);
        renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, exposure, true});
        if (useEnvironment) {
            scene.environment_ = environmentPath.empty()
                                     ? XOS::Nerion::Environment::Studio()
                                     : XOS::Nerion::Environment::LoadHdr(environmentPath);
        }
        glfwSetWindowTitle(window.get(), "Nerion — Dragon Attenuation");
        glfwFocusWindow(window.get());
        std::cout << "Loaded Dragon Attenuation" << std::endl;
    } else if (!emptyScene) {
        const auto asset = XOS::Nerion::ModelLoader{}.Load(modelPath);
        scene.Add(asset.scene_);
        // A Gaussian asset adds one cloud to its imported group.
        if (asset.scene_->Children().size() == 1) {
            input.full_cloud_ = std::dynamic_pointer_cast<XOS::Nerion::GaussianSplats>(
                asset.scene_->Children().front());
        }
        constexpr std::size_t kPreviewSplats = 49152;
        if (input.full_cloud_ && input.full_cloud_->Splats().size() > 2 * kPreviewSplats) {
            input.preview_cloud_ = input.full_cloud_->CreatePreview(kPreviewSplats);
            input.preview_cloud_->visible_ = false;
            asset.scene_->Add(input.preview_cloud_);
        }
        if (!clipName.empty() || !asset.animations_.empty()) {
            const auto clip = clipName.empty() ? asset.animations_.begin()
                                               : std::ranges::find_if(
                                                     asset.animations_, [&](const auto& candidate) {
                                                         return candidate->name_ == clipName;
                                                     });
            if (clip == asset.animations_.end()) {
                throw std::runtime_error("Requested animation clip was not found");
            }
            mixer.ClipAction(*clip).Play();
            clipName = (*clip)->name_;
        }
        if (modelPath.stem() == "Michelle") {
            camera.position_.Set(0.85f, 1.55f, 3.4f);
            camera.LookAt(0, 0.88f, 0);
        } else {
            // Keep an oblique preview while fitting the actual View aspect and model scale.
            camera = XOS::Nerion::PerspectiveCamera{40};
            camera.position_.Set(0.37f, 0.24f, 1.35f);
            XOS::Nerion::PixelSize pixels;
            glfwGetFramebufferSize(window.get(), &pixels.width_, &pixels.height_);
            camera.Frame(*asset.scene_, pixels.width_ > 0 && pixels.height_ > 0 ? pixels : windowSize,
                         1.18f);
        }
        input.orbit_.emplace(camera);
        renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, exposure, true});
        renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});
        if (useEnvironment) {
            scene.environment_           = environmentPath.empty()
                                               ? XOS::Nerion::Environment::Studio()
                                               : XOS::Nerion::Environment::LoadHdr(environmentPath);
            scene.environment_intensity_ = 1.2f;
        }
        const auto key =
            std::make_shared<XOS::Nerion::DirectionalLight>(XOS::Nerion::Color{1, 0.9f, 0.77f, 1}, 2.8f);
        key->position_.Set(2, 4, 5);
        const auto fill =
            std::make_shared<XOS::Nerion::DirectionalLight>(XOS::Nerion::Color{0.57f, 0.73f, 1, 1}, 0.75f);
        fill->position_.Set(-2, 3, 3);
        scene.Add(key);
        scene.Add(fill);
        scene.Add(std::make_shared<XOS::Nerion::AmbientLight>(XOS::Nerion::Color{0.72f, 0.81f, 1, 1}, 0.65f));
        const auto title = std::string{"Nerion — "} + modelPath.stem().string() +
                           (clipName.empty() ? "" : " — " + std::string{clipName}) +
                           " · 拖动旋转 · 滚轮缩放 · Home 取景";
        glfwSetWindowTitle(window.get(), title.c_str());
        glfwFocusWindow(window.get());
        std::cout << "Loaded " << modelPath.filename().string() << ' ' << clipName << std::endl;
    }
    // The viewer's reduced-resolution override applies only to the enabled preview mode.
    const auto setQuality = [&](RenderQuality mode) {
        scene.SetRenderQuality(mode);
        const bool enabled = mode == RenderQuality::HIGH;
        if (screenDownsample == 4) {
            scene.ResetScreenSpaceLighting();
            if (enabled) {
                scene.SetScreenSpaceIndirectLight(
                    XOS::Nerion::ScreenSpaceIndirectLightOptions{
                        .downsample_ = 4, .history_weight_ = 0.85f});
                scene.SetScreenSpaceAmbientOcclusion(
                    XOS::Nerion::ScreenSpaceAmbientOcclusionOptions{.downsample_ = 4});
                scene.SetScreenSpaceReflections(XOS::Nerion::ScreenSpaceReflectionOptions{
                    .max_steps_ = 20, .downsample_ = 2, .history_weight_ = 0.86f,
                    .prefilter_rough_reflections_ = true});
            }
        }
        // Explicit effect switches take precedence over either set of preview defaults.
        if (!enableGi) {
            scene.SetScreenSpaceIndirectLight(std::nullopt);
        }
        if (!enableAo) {
            scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
        }
        if (!enableSsr) {
            scene.SetScreenSpaceReflections(std::nullopt);
        }
        if (indirectDemo && !emptyScene) {
            glfwSetWindowTitle(window.get(), enabled
                ? "Nerion — 间接光 · 高质量开启 · H 切换"
                : "Nerion — 间接光 · 高质量关闭 · H 切换");
        }
    };
    setQuality(quality.value_or(indirectDemo ? RenderQuality::HIGH : RenderQuality::NORMAL));

    if (msaaSamples) {
        // Use the host override after the selected sample has configured its default quality.
        scene.SetMsaaSamples(*msaaSamples);
    }
    if (toneMapping) {
        // Frosted glass uses a floating-point backdrop even when the curve is disabled.
        renderer.SetOutputTransform(
            {*toneMapping, exposure, true, frostedGlass || unrealBloom || dragonGallery});
    }
    // Draw commands referenced by the filtered overlay.
    XOS::Nerion::Canvas2D hud;
    hud.FillRect({0, 0, 190, 56}, {0.12f, 0.19f, 0.28f, 0.92f});
    hud.FillRect({12, 13, 44, 30}, {0.24f, 0.82f, 0.63f, 1});
    hud.FillRect({67, 13, 44, 30}, {0.38f, 0.72f, 1.0f, 1});
    hud.FillRect({122, 13, 44, 30}, {0.96f, 0.67f, 0.42f, 1});
#if defined(NXR_HAS_SKIA)
    // The opaque Skia stage is under the 3D layer and has its own retained texture.
    auto* sambaStage = sambaShowcase ? &renderer.CreateView<XOS::Nerion::SkiaView>() : nullptr;
#endif
    const XOS::Nerion::Camera& sceneCamera =
        profileWideLines ? static_cast<const XOS::Nerion::Camera&>(wideLineCamera) : camera;
    [[maybe_unused]] auto& sceneView = renderer.CreateView<XOS::Nerion::SceneView>(scene, sceneCamera);
    if (orbitProfileScale && !input.orbit_) {
        throw std::invalid_argument("Orbit profiling requires a directly loaded --model");
    }
    if (bokehFocus || unrealBloom || afterimage) {
        // Apply lens effects and the temporal trail in order while leaving the HUD untouched.
        std::vector<XOS::Nerion::PostEffect> effects;
        if (bokehFocus) {
            effects.push_back(XOS::Nerion::PostEffect::Bokeh(*bokehFocus, 0.025f, 0.08f));
        }
        if (unrealBloom) {
            effects.push_back(XOS::Nerion::PostEffect::UnrealBloom(0.85f, 0.4f, 0.85f));
        }
        if (afterimage) {
            effects.push_back(XOS::Nerion::PostEffect::Afterimage(*afterimage));
        }
        sceneView.SetPostEffects(std::move(effects));
    }
    if (previewDepth) {
        renderer.SetOutputTransform({});
        sceneView.SetDepthVisualization(true);
    }
#if defined(NXR_HAS_SKIA)
    // A manual HUD whose GPU image stays valid while the 3D scene animates underneath.
    XOS::Nerion::SkiaView* skiaOverlay  = nullptr;
    const auto     paintSkiaHud = [](SkCanvas& canvas) {
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(0xe614273a);
        canvas.drawRoundRect(SkRect::MakeWH(164, 48), 12, 12, paint);
        paint.setColor(0xff3edbaf);
        canvas.drawCircle(24, 24, 12, paint);
        paint.setColor(0xff69b8ff);
        canvas.drawRoundRect(SkRect::MakeXYWH(47, 14, 100, 5), 2.5f, 2.5f, paint);
        canvas.drawRoundRect(SkRect::MakeXYWH(47, 26, 70, 5), 2.5f, 2.5f, paint);
    };
    float          hudPaintScale = 0;
    XOS::Nerion::PixelSize hudPaintSize;
    XOS::Nerion::PixelSize scenePaintSize;
    float          scenePaintScale = 0;
#endif
    // Overlay view retained by the root group.
    if (skiaHud) {
#if defined(NXR_HAS_SKIA)
        skiaOverlay = &renderer.CreateView<XOS::Nerion::SkiaView>();
        if (!sambaShowcase) {
            skiaOverlay->SetBounds({24, 24, 164, 48});
            skiaOverlay->SetFilters({XOS::Nerion::ViewFilter::Opacity(0.9f)});
        }
#else
        throw std::logic_error("--skia-hud requires a Skia-enabled renderer build");
#endif
    } else if (mesh) {
        auto& hudView = renderer.CreateView<XOS::Nerion::CanvasView>(hud);
        hudView.SetBounds({24, 24, 190, 56});
        hudView.SetFilters({XOS::Nerion::ViewFilter::Opacity(0.84f)});
    }

    // Static previews keep the last drawable until the window system asks for another frame.
    glfwSetWindowUserPointer(window.get(), &input);
    glfwSetWindowRefreshCallback(window.get(), OnWindowRefresh);
    glfwSetFramebufferSizeCallback(window.get(), OnFramebufferSize);
    glfwSetWindowContentScaleCallback(window.get(), OnContentScale);
    std::optional<std::array<double, 2>> fatlineDrag;
    constexpr std::array fatlineKeys{GLFW_KEY_W, GLFW_KEY_D};
    std::array<bool, fatlineKeys.size()> fatlineKeysHeld{};
    if (input.orbit_) {
        // Record mouse-down before the first cursor event and cancel a drag if the window loses focus.
        glfwSetMouseButtonCallback(window.get(), [](GLFWwindow* handle, int button, int action, int) {
            if (button != GLFW_MOUSE_BUTTON_LEFT) {
                return;
            }
            auto& state = PreviewWindowInput::From(handle);
            if (action == GLFW_PRESS) {
                double x, y;
                glfwGetCursorPos(handle, &x, &y);
                state.orbit_->BeginDrag({static_cast<float>(x), static_cast<float>(y)});
            } else {
                state.orbit_->EndDrag();
                state.Settle();
            }
        });
        glfwSetWindowFocusCallback(window.get(), [](GLFWwindow* handle, int focused) {
            if (!focused) {
                auto& state = PreviewWindowInput::From(handle);
                state.orbit_->EndDrag();
                state.Settle();
            }
        });
        // Native callbacks run on the presentation thread. Coalesce input into the next frame.
        glfwSetCursorPosCallback(window.get(), [](GLFWwindow* handle, double x, double y) {
            auto& state = PreviewWindowInput::From(handle);
            if (state.orbit_->Drag({static_cast<float>(x), static_cast<float>(y)})) {
                state.CameraMoved();
            }
        });
        glfwSetScrollCallback(window.get(), [](GLFWwindow* handle, double, double steps) {
            auto& state = PreviewWindowInput::From(handle);
            if (state.orbit_->Zoom(steps)) {
                state.CameraMoved();
            }
        });
    } else if (fatline) {
        // Input requests a new frame. A resting inspection camera keeps its last drawable.
        glfwSetInputMode(window.get(), GLFW_STICKY_KEYS, GLFW_TRUE);
        glfwSetMouseButtonCallback(window.get(), [](GLFWwindow* handle, int button, int, int) {
            if (button == GLFW_MOUSE_BUTTON_LEFT) {
                OnWindowRefresh(handle);
            }
        });
        glfwSetCursorPosCallback(window.get(), [](GLFWwindow* handle, double, double) {
            if (glfwGetMouseButton(handle, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) {
                OnWindowRefresh(handle);
            }
        });
    }
    // Wake a resting window for a single redraw and ignore repeat for mode changes.
    glfwSetKeyCallback(window.get(), [](GLFWwindow* handle, int key, int, int action, int) {
        if (key == GLFW_KEY_H && action == GLFW_PRESS) {
            auto& state = PreviewWindowInput::From(handle);
            state.toggle_quality_ = !state.toggle_quality_;
            state.dirty_ = true;
        } else if (key == GLFW_KEY_HOME && action == GLFW_PRESS) {
            auto& state = PreviewWindowInput::From(handle);
            if (state.orbit_) {
                state.frame_model_ = true;
                state.dirty_       = true;
            }
        } else if (key == GLFW_KEY_W || key == GLFW_KEY_D) {
            OnWindowRefresh(handle);
        }
    });
    const bool              animated   = mesh || points || !clipName.empty() || simulatePhysics;
    const bool              continuous = animated || face || frameLimit > 0;
    // Static model inspection sleeps between input events. Its default budget measures total
    // host CPU capacity so a parallel camera update does not wait for the equivalent of one core.
    const unsigned cpuCores = input.orbit_ && (!continuous || orbitProfileScale) && !cpuBudgetSpecified
        ? std::max(1u, std::thread::hardware_concurrency()) : 1;
    XOS::Nerion::sample::FramePacer pacer{frameRate, gpuBudget, cpuBudget, cpuCores};
    // Successful frame count, warm-up interval, and drained timing measurements.
    unsigned           frames = 0;
    const unsigned     warmup = std::min(30u, frameLimit / 4);
    std::vector<float> gpuSamples;
    std::vector<double> submitSamples;
    XOS::Nerion::PixelSize     measuredSize;
    // Diagnostic mode checks both the initial drawable and a non-square runtime resize.
    XOS::Nerion::PixelSize checkedSize;
    unsigned       surfaceChecks{};
    const double   start = glfwGetTime();
    // Face Cap opens on the recorded clip. Space switches to the manual expression cycle.
    constexpr std::array faceKeys{
        GLFW_KEY_1, GLFW_KEY_2, GLFW_KEY_3, GLFW_KEY_4, GLFW_KEY_5, GLFW_KEY_SPACE};
    std::array<bool, faceKeys.size()> faceKeysHeld{};
    constexpr double                  expressionHold  = 2.4;
    bool                              faceLoop        = !face || !face->HasRecording();
    double                            faceLoopStart   = start;
    const auto                        updateFaceTitle = [&] {
        const auto label = face->Label();
        const bool recording = face->Expression() == XOS::Nerion::sample::MorphShowcase::recorded_;
        const auto title = "Face Morph — " + std::string{label} +
                           (recording  ? " · Loop"
                                                   : faceLoop ? " · Auto"
                                                              : " · Hold") +
                           " — 1 Neutral / 2 Angry / 3 Surprised / 4 Sad" +
                           (face->HasRecording() ? " / 5 Recorded / Space" : " / Space");
        glfwSetWindowTitle(window.get(), title.c_str());
    };
    if (face) {
        if (face->HasRecording()) {
            face->Select(XOS::Nerion::sample::MorphShowcase::recorded_, start);
        }
        updateFaceTitle();
    }
#if defined(NXR_HAS_BULLET)
    double lastPhysics = start;
#endif
    double nextFrame       = start;
    double lastPresent     = start;
    double profileStart    = start;
    auto   lastCpu         = std::clock();
    auto   profileCpuStart = lastCpu;
    while (!glfwWindowShouldClose(window.get()) && (frameLimit == 0 || frames < frameLimit)) {
        @autoreleasepool {
            const double now = glfwGetTime();
            if (input.preview_until_ > 0 && input.preview_until_ <= now) {
                input.Settle();
            }
            if (!dirty && !continuous) {
                if (input.preview_until_ > now) {
                    // Wake once after motion stops so the retained image regains full detail.
                    glfwWaitEventsTimeout(input.preview_until_ - now);
                } else {
                    glfwWaitEvents();
                }
                continue;
            }
            if (now < nextFrame) {
                glfwWaitEventsTimeout(nextFrame - now);
                continue;
            }
            glfwPollEvents();
            if (input.toggle_quality_) {
                input.toggle_quality_ = false;
                setQuality(scene.GetRenderQuality() == RenderQuality::HIGH
                    ? RenderQuality::NORMAL : RenderQuality::HIGH);
            }
            if (frameLimit == 0 && glfwGetWindowAttrib(window.get(), GLFW_ICONIFIED)) {
                glfwWaitEvents();
                continue;
            }
            // Physical framebuffer extent reported by GLFW.
            XOS::Nerion::PixelSize size;
            glfwGetFramebufferSize(window.get(), &size.width_, &size.height_);
            if (input.frame_model_ && size.width_ > 0 && size.height_ > 0) {
                input.frame_model_ = false;
                auto fit = camera;
                fit.SetZoom(1);
                if (fit.Frame(scene, size, 1.18f)) {
                    // Restore a stable orbit and clear the drag state only after a successful fit.
                    camera = std::move(fit);
                    input.orbit_.emplace(camera);
                }
            }
            // GLFW content scales. Logical coordinates use the horizontal scale.
            float scaleX, scaleY;
            glfwGetWindowContentScale(window.get(), &scaleX, &scaleY);
            if (profileWideLines && size != XOS::Nerion::sample::kWideLineWorkloadSize) {
                throw std::runtime_error("Wide line profiling requires a 768x512 framebuffer. Got " +
                    std::to_string(size.width_) + 'x' + std::to_string(size.height_));
            }
            if (profileLines) {
                // The native layer needs the display scale. Express the fixed physical stroke
                // width in the renderer's logical units without changing the drawable extent.
                profileLines->material_.width_ = XOS::Nerion::sample::kWideLineWorkloadWidth / scaleX;
            }
            renderer.Resize(size, scaleX);
            if (orbitProfileScale) {
                input.orbit_->BeginDrag({0, 0});
                static_cast<void>(input.orbit_->Drag({4, 0}));
                input.orbit_->EndDrag();
            }
            const float rasterScale = orbitProfileScale.value_or(input.preview_until_ > 0 ? 0.5f : 1.0f);
            if (sceneView.ResolutionScale() != rasterScale) {
                sceneView.SetResolutionScale(rasterScale);
                if (input.preview_cloud_) {
                    input.preview_cloud_->visible_ = rasterScale < 1;
                    input.full_cloud_->visible_ = !input.preview_cloud_->visible_;
                }
            }
            if (fatline) {
                for (std::size_t i = 0; i < fatlineKeys.size(); ++i) {
                    const bool pressed = glfwGetKey(window.get(), fatlineKeys[i]) == GLFW_PRESS;
                    if (pressed && !fatlineKeysHeld[i]) {
                        if (fatlineKeys[i] == GLFW_KEY_W) {
                            fatline->ToggleWorldUnits();
                        } else {
                            fatline->ToggleDashes();
                        }
                    }
                    fatlineKeysHeld[i] = pressed;
                }
                if (glfwGetMouseButton(window.get(), GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) {
                    std::array<double, 2> position;
                    glfwGetCursorPos(window.get(), &position[0], &position[1]);
                    if (fatlineDrag) {
                        fatline->Orbit(camera, position[0] - (*fatlineDrag)[0],
                                              position[1] - (*fatlineDrag)[1]);
                    }
                    fatlineDrag = position;
                } else {
                    fatlineDrag.reset();
                }
            }
            if (face) {
                auto       selected     = face->Expression();
                const bool previousLoop = faceLoop;
                for (std::size_t i = 0; i < faceKeys.size(); ++i) {
                    const bool pressed = glfwGetKey(window.get(), faceKeys[i]) == GLFW_PRESS;
                    if (pressed && !faceKeysHeld[i]) {
                        if (i < XOS::Nerion::sample::MorphShowcase::expressions_.size() ||
                            (i == XOS::Nerion::sample::MorphShowcase::recorded_ && face->HasRecording())) {
                            selected = i;
                            faceLoop = false;
                        } else if (faceKeys[i] == GLFW_KEY_SPACE) {
                            faceLoop      = !faceLoop;
                            faceLoopStart = now;
                            if (selected < XOS::Nerion::sample::MorphShowcase::expressions_.size()) {
                                faceLoopStart -= double(selected) * expressionHold;
                            }
                        }
                    }
                    faceKeysHeld[i] = pressed;
                }
                if (faceLoop) {
                    selected = static_cast<std::size_t>((now - faceLoopStart) / expressionHold) %
                               XOS::Nerion::sample::MorphShowcase::expressions_.size();
                }
                if (selected != face->Expression() || faceLoop != previousLoop) {
                    face->Select(selected, now);
                    updateFaceTitle();
                }
                dirty |= face->Update(now);
                if (!dirty && frameLimit == 0) {
                    // Poll for keys while holding an expression, with the last image retained.
                    nextFrame = now + pacer.Interval();
                    continue;
                }
            }
            // Seconds elapsed since animation started.
            const auto time = static_cast<float>(glfwGetTime() - start);
            if (mesh) {
                mesh->rotation_.Set(0.35f, 0.7f + time * 0.7f, 0.1f);
            }
            if (points) {
                points->rotation_.Set(0.24f, time * 0.55f, -0.2f);
            }
            mixer.SetTime(time);
#if defined(NXR_HAS_BULLET)
            if (simulatePhysics) {
                scene.StepPhysics(static_cast<float>(now - lastPhysics));
                lastPhysics = now;
            }
#endif
            // Present the manually updated GPU textures, or use the one-call rendering API.
            const auto submit = [&] {
#if defined(NXR_HAS_SKIA)
                if (skiaOverlay) {
                    if (size != hudPaintSize || hudPaintScale != scaleX) {
                        if (sambaStage) {
                            const XOS::Nerion::Vec2 extent{size.width_ / scaleX, size.height_ / scaleX};
                            XOS::Nerion::sample::LayoutSambaScene(sceneView, extent);
                            renderer.Draw(*sambaStage, [&](SkCanvas& canvas) {
                                XOS::Nerion::sample::PaintSambaStage(canvas, extent);
                            });
                            renderer.Draw(*skiaOverlay, [&](SkCanvas& canvas) {
                                XOS::Nerion::sample::PaintSambaHud(canvas, extent);
                            });
                        } else {
                            renderer.Draw(*skiaOverlay, paintSkiaHud);
                        }
                        hudPaintScale = scaleX;
                        hudPaintSize  = size;
                    }
                    if (animated || (input.orbit_ && dirty) ||
                        size != scenePaintSize || scenePaintScale != scaleX) {
                        renderer.UpdateView(sceneView);
                        scenePaintSize  = size;
                        scenePaintScale = scaleX;
                    }
                    return renderer.Compose();
                }
#endif
                return renderer.Render();
            };
            const double submitStart = profile ? glfwGetTime() : 0.0;
            if (submit() == XOS::Nerion::FrameStatus::RENDERED) {
                ++frames;
                if (profile && frames > warmup) {
                    submitSamples.push_back((glfwGetTime() - submitStart) * 1000);
                }
                if (checkSurfaceSize && checkedSize != size) {
                    int width, height;
                    glfwGetWindowSize(window.get(), &width, &height);
                    const auto drawable = layer.drawableSize;
                    std::cout << "Window " << width << 'x' << height << ", framebuffer "
                              << size.width_ << 'x' << size.height_ << ", drawable "
                              << drawable.width << 'x' << drawable.height << ", scale "
                              << layer.contentsScale << " (host " << scaleX << ')' << std::endl;
                    if (drawable.width != size.width_ || drawable.height != size.height_ ||
                        layer.contentsScale != scaleX) {
                        throw std::runtime_error(
                            "Presentation layer differs from the host framebuffer");
                    }
                    checkedSize = size;
                    ++surfaceChecks;
                }
                if (checkSurfaceSize && frames == 4) {
                    glfwSetWindowSize(window.get(), 721, 503);
                }
                dirty          = false;
                lastPresent    = glfwGetTime();
                const auto cpu = std::clock();
                pacer.ObserveCpu(double(cpu - lastCpu) / CLOCKS_PER_SEC);
                lastCpu = cpu;
                if (options.enable_gpu_timing_) {
                    auto completed = renderer.TakeGpuFrameTimes();
                    pacer.Observe(completed);
                    if (frames == warmup) {
                        profileStart    = lastPresent;
                        profileCpuStart = cpu;
                    } else if (profile && frames > warmup) {
                        measuredSize = size;
                        gpuSamples.insert(gpuSamples.end(), completed.begin(), completed.end());
                    }
                }
                nextFrame = std::max(nextFrame, now) + pacer.Interval();
            } else {
                glfwWaitEventsTimeout(0.004);
                if (frameLimit > 0 && glfwGetTime() - lastPresent > 15.0) {
                    throw std::runtime_error("Timed out waiting for drawable frames");
                }
            }
        }
    }
    glfwSetWindowRefreshCallback(window.get(), nullptr);
    glfwSetFramebufferSizeCallback(window.get(), nullptr);
    glfwSetWindowContentScaleCallback(window.get(), nullptr);
    glfwSetKeyCallback(window.get(), nullptr);
    glfwSetMouseButtonCallback(window.get(), nullptr);
    glfwSetWindowFocusCallback(window.get(), nullptr);
    glfwSetCursorPosCallback(window.get(), nullptr);
    glfwSetScrollCallback(window.get(), nullptr);
    glfwSetWindowUserPointer(window.get(), nullptr);
    if (profile && frames > warmup) {
        auto completed = renderer.TakeGpuFrameTimes();
        gpuSamples.insert(gpuSamples.end(), completed.begin(), completed.end());
        ReportGpuProfile(
            gpuSamples,
            submitSamples,
            frames - warmup,
            lastPresent - profileStart,
            double(lastCpu - profileCpuStart) / CLOCKS_PER_SEC,
            measuredSize);
    }
    renderer.DetachSurface();
    if (checkSurfaceSize && surfaceChecks < 2) {
        throw std::runtime_error("The resized drawable was never presented");
    }
    if (frameLimit > 0 && frames != frameLimit) {
        throw std::runtime_error("Window closed before the frame test completed");
    }
    std::cout << "Presented " << frames << " frames\n";
}

}  // namespace

/**
 * @brief Report native viewer startup or frame errors with a nonzero exit status.
 * @param argc Number of command-line arguments.
 * @param argv Command-line arguments including the program name.
 * @return Zero when the run completes successfully, or a nonzero exit status on failure.
 */
int main(int argc, char** argv) {
    @autoreleasepool {
        try {
            Run(argc, argv);
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
}

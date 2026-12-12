/**
 * @file main.cc
 * @brief Verify exclusive display-driven presentation through the production window facade.
 */
#include "samba.h"

#include "../../../../components/nerion/platform/shell/window.h"
#include "../../../../components/nerion/platform/shell/window-placement.h"
#include "../../../../components/nerion/scene/camera/perspective.h"
#include "../../../../components/nerion/scene/scene.h"
#include "../../../../components/nerion/scene/mesh.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
/**
 * @brief Fail the test without hiding the native operation that diverged.
 */
void Require(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check every anchor and both clamp directions independently of the installed monitors.
 */
void VerifyPlacement() {
    using namespace XOS::Nerion;
    const DesktopScreen screen{
        .x_ = -1600, .y_ = -200, .width_ = 1200, .height_ = 900, .scale_ = 1.5f};
    constexpr std::array<int, 3> kLeft{-1600, -1150, -700};
    constexpr std::array<int, 3> kTop{-200, 175, 550};
    for (int index = 0; index < 9; ++index) {
        const auto result = Detail::FitWindow(
            screen, {200, 100}, screen.scale_, static_cast<WindowAnchor>(index), {});
        Require(
            result.origin_ == std::pair{kLeft[index % 3], kTop[index / 3]},
            "Incorrect mixed-DPI anchor");
    }
    const auto oversized =
        Detail::FitWindow(screen, {3000, 2000}, screen.scale_, WindowAnchor::CENTER, {});
    Require(
        oversized.logical_ == PixelSize{800, 600} && oversized.origin_ == std::pair{-1600, -200},
        "Oversized window did not fit the output");
    const auto extreme = Detail::FitWindow(
        screen,
        {200, 100},
        screen.scale_,
        {},
        {std::numeric_limits<int>::min(), std::numeric_limits<int>::max()});
    Require(extreme.origin_ == std::pair{-1600, 550}, "Overflow while clamping free placement");
}

}

/**
 * @brief Exercise first draw, coalescing, animation, idle, resize, monitor queries and shutdown.
 * @param argc Argument count, including the executable.
 * @param argv Optional backend, ANGLE provider and burst measurement switch.
 * @return Zero when every lifecycle check succeeds.
 */
int main(int argc, char** argv) {
    using namespace XOS::Nerion;
    using namespace std::chrono_literals;
    try {
        VerifyPlacement();
        DesktopWindowOptions options{
            .title_ = "Nerion exclusive display test", .width_ = 240, .height_ = 160};
        bool                  measureBurst = false;
        bool                  stills       = false;
        std::filesystem::path samba, captures;
        for (int index = 1; index < argc; ++index) {
            const std::string_view arg(argv[index]);
            if (arg == "metal") {
                options.renderer_.backend_ = Backend::METAL;
            } else if (arg == "gles") {
                options.renderer_.backend_ = Backend::GLES;
            } else if (arg == "vulkan") {
                options.renderer_.backend_ = Backend::VULKAN;
            } else if (arg == "d3d12") {
                options.renderer_.backend_ = Backend::D3D12;
            } else if (arg.starts_with("--angle-dir=")) {
                options.renderer_.angle_library_directory_ = arg.substr(12);
            } else if (arg.starts_with("--samba=")) {
                samba = arg.substr(8);
            } else if (arg.starts_with("--captures=")) {
                captures = arg.substr(11);
            } else if (arg == "--stills") {
                stills = true;
            } else if (arg == "--burst") {
                measureBurst = true;
            } else {
                throw std::invalid_argument(
                    "Expected a backend, --samba=GLB, --captures=DIR, --angle-dir=DIR, --stills or --burst");
            }
        }
        if (!samba.empty()) {
            VerifySambaWindow(options, samba, captures, stills);
            return 0;
        }
        DesktopWindow window(options);
        Require(
            options.renderer_.backend_ == Backend::AUTOMATIC ||
                window.Renderer().GetBackend() == options.renderer_.backend_,
            "Explicit backend changed");
        const auto scene     = std::make_shared<Scene>();
        const auto camera    = std::make_shared<PerspectiveCamera>();
        camera->position_.z_ = 4;
        auto mesh            = scene->CreateChild<Mesh>(
            Geometry::Box(),
            MeshBasicMaterial{
                           {0.18f, 0.5f, 0.02f, 1}
        });
        window.Renderer().CreateSceneView(scene, camera);
        constexpr std::size_t kBurst = 16384;
        std::vector<double>   burstTimes;
        std::vector<double>   ticks;
        ticks.reserve(100);
        burstTimes.reserve(99);
        window.SetFrameCallback([&](double seconds) {
            ticks.push_back(seconds);
            mesh->position_.x_ = 0.1f;
            if (ticks.size() < 100) {
                if (measureBurst) {
                    /*
                     * Measure request dispatch on the UI thread independently of display pacing.
                     * Each burst changes the scene once and must still produce one submission.
                     */
                    const auto start = std::chrono::steady_clock::now();
                    for (std::size_t request = 0; request < kBurst; ++request) {
                        window.RequestRenderNextFrame();
                    }
                    burstTimes.push_back(
                        std::chrono::duration<double, std::nano>(
                            std::chrono::steady_clock::now() - start)
                            .count() /
                        kBurst);
                } else {
                    window.RequestRenderNextFrame();
                    window.RequestRenderNextFrame();
                }
            }
        });
        const auto pump = [&](auto done) {
            const auto deadline = std::chrono::steady_clock::now() + 8s;
            while (!done() && window.GetLastError().empty() &&
                   std::chrono::steady_clock::now() < deadline && window.Pump(20ms)) {
            }
            if (!window.GetLastError().empty()) {
                throw std::runtime_error(window.GetLastError());
            }
            Require(done(), "Timed out waiting for the native display");
        };
        pump([&] { return window.GetFrameCount() >= 100; });
        Require(
            ticks.size() == 100 && ticks.front() == 0 &&
                std::adjacent_find(ticks.begin(), ticks.end(), std::greater_equal<>()) ==
                    ticks.end(),
            "Frame callback count or timestamps diverged from native submissions");
        const auto screen = window.GetScreen();
        Require(
            screen && screen->width_ > 0 && !window.GetScreens().empty(),
            "Missing current display");
        for (int i = 0; i < 4; ++i) {
            window.Pump(20ms);
        }
        Require(
            window.GetFrameCount() == 100, "Static window rendered without damage or a request");
        window.SetFrameCallback({});
        /*
         * The first frame at the new extent also changes quality on the same native surface.
         */
        scene->SetHighQualityRendering();
        Require(window.SetSize(300, 200), "Native resize failed");
        pump([&] { return window.GetFrameCount() > 100 && window.GetSize().first == 300; });
        if (window.GetPosition()) {
            for (int index = 0; index < 9; ++index) {
                Require(
                    window.SetAnchor(static_cast<WindowAnchor>(index)), "Native anchor rejected");
#if defined(__APPLE__)
                const auto expected =
                    Detail::FitWindow(*screen, {300, 200}, 1, static_cast<WindowAnchor>(index), {});
                const auto actual = window.GetPosition();
                if (actual != expected.origin_) {
                    std::cerr << "anchor=" << index << " expected=(" << expected.origin_.first
                              << ", " << expected.origin_.second << ") actual=("
                              << actual.value().first << ", " << actual.value().second
                              << ") screen=" << screen->width_ << 'x' << screen->height_ << '\n';
                    throw std::runtime_error("AppKit placed the window at the wrong anchor");
                }
#endif
            }
            Require(window.SetPosition(screen->x_ + 70, screen->y_ + 70), "Native move failed");
            static_cast<void>(window.BringToTop());
            Require(
                window.SetAlwaysOnTop(true) && window.SetAlwaysOnTop(false),
                "Stacking request failed");
        }
        const auto frame = window.Renderer().RenderToImage({80, 80});
        Require(
            frame.pixels_.at(3) == 0 && frame.pixels_.at((40 * 80 + 40) * 4 + 3) > 0,
            "Transparent background or opaque geometry changed");
        /*
         * Midtones distinguish missing and double sRGB encoding even when alpha and primary
         * colors appear correct. Sample the same window renderer after resize and relocation.
         */
        constexpr auto center = (40 * 80 + 40) * 4;
        Require(
            std::abs(int(frame.pixels_[center]) - 118) <= 1 &&
                std::abs(int(frame.pixels_[center + 1]) - 188) <= 1 &&
                std::abs(int(frame.pixels_[center + 2]) - 39) <= 1,
            "Desktop window midtones did not receive the sRGB display transform once");
        std::vector<double> intervals;
        for (std::size_t i = 1; i < ticks.size(); ++i) {
            intervals.push_back(1000 * (ticks[i] - ticks[i - 1]));
        }
        std::ranges::sort(intervals);
        std::cout << "exclusive frames=100 driver=" << window.Renderer().GetDriverName()
                  << " screen_hz=" << screen->refresh_hz_
                  << " tick_interval_ms_p95=" << intervals[intervals.size() * 95 / 100] << '\n';
        if (measureBurst) {
            std::ranges::sort(burstTimes);
            std::cout << "requests_per_tick=" << kBurst
                      << " request_ns_p50=" << burstTimes[burstTimes.size() / 2]
                      << " request_ns_p95=" << burstTimes[burstTimes.size() * 95 / 100] << '\n';
        }
        options.width_  = 96;
        options.height_ = 96;
        auto second     = std::make_unique<DesktopWindow>(options);
        /*
         * Move and map events can legitimately repaint the first window. Sample once those
         * events have drained, then isolate a request issued only to the second window.
         */
        pump([&] { return second->GetFrameCount() != 0; });
        const auto settleUntil = std::chrono::steady_clock::now() + 150ms;
        pump([&] { return std::chrono::steady_clock::now() >= settleUntil; });
        const auto before       = window.GetFrameCount();
        const auto secondBefore = second->GetFrameCount();
        second->RequestRenderNextFrame();
        pump([&] { return second->GetFrameCount() > secondBefore; });
        Require(window.GetFrameCount() == before, "A second window dirtied an idle renderer");

        /*
         * Native dispatch must retain its working state across destruction by the user callback.
         */
        second->SetFrameCallback([&](double) { second.reset(); });
        second->RequestRenderNextFrame();
        pump([&] { return !second; });
        window.Close();
        Require(window.IsClosed(), "Window did not close");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

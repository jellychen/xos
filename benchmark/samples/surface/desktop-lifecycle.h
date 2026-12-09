/**
 * @file desktop-lifecycle.h
 * @brief Shared onscreen lifecycle sequence for AppKit and Win32 hosts.
 */

#ifndef NXR_BENCHMARK_DESKTOP_LIFECYCLE_H
#define NXR_BENCHMARK_DESKTOP_LIFECYCLE_H

#include "surface-smoke.h"

#include <chrono>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace XOS::Nerion::Benchmark {

/**
 * @brief Run the same native-window acceptance sequence with either desktop host.
 * @tparam Window Host owning a window and exposing its surface, layout and event pump.
 * @param argc Number of host program arguments.
 * @param argv Command line supporting an explicit backend, ANGLE path and a Skia probe.
 * @param defaultBackend Native backend selected without a command-line override.
 * @return Zero after the lifecycle has been presented and retained pixels checked.
 */
template <class Window>
int RunDesktopLifecycle(int argc, char** argv, Backend defaultBackend) {
    constexpr int   initialWidth  = 412;
    constexpr int   initialHeight = 276;
    constexpr int   finalWidth    = 321;
    constexpr int   finalHeight   = 459;
    IsolatedOptions options{.backend_ = defaultBackend};
    bool            skia = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument{argv[index]};
        if (argument == "--backend=metal") {
            options.backend_ = Backend::METAL;
        } else if (argument == "--backend=gles") {
            options.backend_ = Backend::GLES;
        } else if (argument == "--backend=vulkan") {
            options.backend_ = Backend::VULKAN;
        } else if (argument.starts_with("--angle-dir=")) {
            options.angle_library_directory_ = argument.substr(12);
        } else if (argument == "--skia") {
            skia = true;
        } else {
            throw std::invalid_argument("Unknown surface smoke option: " + std::string{argument});
        }
    }

    // Destroy the renderer before the currently borrowed window on every exit path.
    auto         window = std::make_unique<Window>(initialWidth, initialHeight);
    SurfaceSmoke smoke{options, skia};
    const auto   until = [&](std::string_view stage, const auto& ready) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        do {
            window->Pump();
            if (ready()) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        } while (std::chrono::steady_clock::now() < deadline);
        throw std::runtime_error("Timed out waiting for native surface " + std::string{stage});
    };
    const auto [initial, initialScale] = window->Layout();
    smoke.Attach(window->PresentationSurface());
    smoke.Resize(initial, initialScale);
    until("first presentation", [&] { return smoke.Present(true); });
    window->VerifyLayout(initial, initialScale);
    smoke.VerifyRetained(false);
    until("standalone MSAA presentation", [&] { return smoke.PresentStandalone(); });
    until("retained MSAA presentation", [&] { return smoke.PresentRetainedScene(true); });
    until("retained MSAA presentation without repaint", [&] {
        return smoke.PresentRetainedScene(false);
    });
    // Republish the linear image before testing the independently retained HUD.
    smoke.UpdateScene();

    smoke.ChangeSceneColor();
    smoke.VerifyRetained(false);
    smoke.UpdateScene();
    until("compose-only presentation", [&] { return smoke.Present(false); });
    smoke.VerifyRetained(true);
    smoke.VerifyEmptyExtent();

    window->SetSize(finalWidth, finalHeight);
    until("resize", [&] {
        const auto current = window->Layout().first;
        return current != initial && current.width_ < current.height_;
    });
    const auto [resized, resizedScale] = window->Layout();
    smoke.Resize(resized, resizedScale);
    until("resized presentation", [&] { return smoke.Present(true); });
    until("resized standalone MSAA presentation", [&] { return smoke.PresentStandalone(); });
    window->VerifyLayout(resized, resizedScale);
    smoke.VerifyRetained(true);

    // Old presentation objects must be released before a new borrowed handle is installed.
    smoke.Detach();
    window.reset();
    smoke.VerifyRetained(true);
    window = std::make_unique<Window>(finalWidth, finalHeight);
    until("replacement window layout", [&] {
        return window->Layout() == std::pair{resized, resizedScale};
    });
    smoke.Attach(window->PresentationSurface());
    smoke.Resize(resized, resizedScale);
    until("reattached compose-only presentation", [&] { return smoke.Present(false); });
    window->VerifyLayout(resized, resizedScale);
    smoke.VerifyRetained(true);
    smoke.Detach();
    const auto backend = options.backend_ == Backend::METAL  ? "metal"
                         : options.backend_ == Backend::GLES ? "gles"
                                                             : "vulkan";
    std::cout << "NXR_SURFACE_SMOKE_PASSED backend=" << backend;
    if (!smoke.Driver().empty()) {
        std::cout << " driver=\"" << smoke.Driver() << '"';
    }
    std::cout << " framebuffer=" << initial.width_ << 'x' << initial.height_ << " -> "
              << resized.width_ << 'x' << resized.height_ << " scale=" << resizedScale
              << " hud=" << (skia ? "skia" : "canvas") << '\n';
    return 0;
}

}  // namespace XOS::Nerion::Benchmark
#endif

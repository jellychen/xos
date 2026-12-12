/**
 * @file desktop-lifecycle.h
 * @brief Shared onscreen lifecycle sequence for AppKit and Win32 hosts.
 */

#ifndef NXR_BENCHMARK_DESKTOP_LIFECYCLE_H
#define NXR_BENCHMARK_DESKTOP_LIFECYCLE_H

#include "surface-smoke.h"
#include "../samba/playback.h"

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
 * @param argv Backend, ANGLE path, Skia probe and optional Samba model and capture directory.
 * @param defaultBackend Native backend selected without a command-line override.
 * @return Zero after the lifecycle has been presented and retained pixels checked.
 */
template <class Window>
int RunDesktopLifecycle(int argc, char** argv, Backend defaultBackend) {
    constexpr int   initialWidth  = 412;
    constexpr int   initialHeight = 276;
    constexpr int   finalWidth    = 321;
    constexpr int   finalHeight   = 459;
    IsolatedOptions       options{.backend_ = defaultBackend};
    bool                  skia = false;
    std::filesystem::path model;
    std::filesystem::path captures;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument{argv[index]};
        if (argument == "--backend=auto") {
            options.backend_ = Backend::AUTOMATIC;
        } else if (argument == "--backend=metal") {
            options.backend_ = Backend::METAL;
        } else if (argument == "--backend=gles") {
            options.backend_ = Backend::GLES;
        } else if (argument == "--backend=vulkan") {
            options.backend_ = Backend::VULKAN;
        } else if (argument == "--backend=d3d12") {
            options.backend_ = Backend::D3D12;
        } else if (argument.starts_with("--angle-dir=")) {
            options.angle_library_directory_ = argument.substr(12);
        } else if (argument.starts_with("--samba=")) {
            model = argument.substr(8);
        } else if (argument.starts_with("--captures=")) {
            captures = argument.substr(11);
        } else if (argument == "--skia") {
            skia = true;
        } else {
            throw std::invalid_argument("Unknown surface smoke option: " + std::string{argument});
        }
    }

    if (!captures.empty() && model.empty()) {
        throw std::invalid_argument("--captures requires --samba=Michelle.glb");
    }

    /*
     * Destroy the renderer before the currently borrowed window on every exit path.
     */
    auto         window = std::make_unique<Window>(initialWidth, initialHeight);
    SurfaceSmoke smoke{options, skia, window->PresentationSurface()};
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
    const auto verify = [&](std::string_view stage, bool updated) {
        try {
            smoke.VerifyRetained(updated);
        } catch (const std::exception& error) {
            throw std::runtime_error(
                std::string{stage} + " on " + std::string{smoke.Driver()} + ": " + error.what());
        }
    };
    const auto [initial, initialScale] = window->Layout();
    smoke.Attach(window->PresentationSurface());
    smoke.Resize(initial, initialScale);
    until("first presentation", [&] { return smoke.Present(true); });
    window->VerifyLayout(initial, initialScale);
    verify("first present", false);

    /*
     * A foreign window ABI must fail before the renderer releases its current drawable.
     * Reuse a live pointer to distinguish validation of the type from a null check.
     */
    const auto foreign = Surface::BorrowOhos(window->PresentationSurface().NativeHandle());
    if (GetSurfaceSupport(foreign.Kind()) != SystemSupport::UNSUPPORTED ||
        GetSurfaceSupport(window->PresentationSurface().Kind(), options.backend_) !=
            SystemSupport::SUPPORTED) {
        throw std::runtime_error("Native window support differs from the active presentation path");
    }
    try {
        smoke.Attach(foreign);
        throw std::runtime_error("The desktop renderer accepted a foreign window ABI");
    } catch (const std::invalid_argument&) {
        /*
         * Recompose immediately, before any resize or reattachment can hide lost state.
         */
        until("rejected foreign window", [&] { return smoke.Present(false); });
        verify("rejected foreign window", false);
    }

    /*
     * Repeated configure callbacks for a live native window must preserve its drawable and Views.
     */
    smoke.Attach(window->PresentationSurface());
    until("repeat attachment without repaint", [&] { return smoke.Present(false); });
    verify("repeated attachment", false);
    until("standalone MSAA presentation", [&] { return smoke.PresentStandalone(); });
    until("retained MSAA presentation", [&] { return smoke.PresentRetainedScene(true); });
    until("retained MSAA presentation without repaint", [&] {
        return smoke.PresentRetainedScene(false);
    });
    // Republish the linear image before testing the independently retained HUD.
    smoke.UpdateScene();

    smoke.ChangeSceneColor();
    verify("before repaint", false);
    smoke.UpdateScene();
    until("compose-only presentation", [&] { return smoke.Present(false); });
    verify("retained composition", true);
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
    verify("resized scene", true);

    // Old presentation objects must be released before a new borrowed handle is installed.
    smoke.Detach();
    verify("detached window still alive", true);
    window.reset();
    verify("offscreen after detach", true);
    window = std::make_unique<Window>(finalWidth, finalHeight);
    until("replacement window layout", [&] {
        return window->Layout() == std::pair{resized, resizedScale};
    });
    smoke.Attach(window->PresentationSurface());
    smoke.Resize(resized, resizedScale);
    until("reattached compose-only presentation", [&] { return smoke.Present(false); });
    window->VerifyLayout(resized, resizedScale);
    verify("replacement window", true);

    /*
     * Applications may feed a linear compositor or select their own tone curve. Retiring
     * and recreating the drawable must preserve this explicit choice until reset.
     */
    smoke.Renderer().SetOutputTransform({.tone_mapping_ = ToneMapping::NEUTRAL, .exposure_ = 0.5f});
    smoke.Detach();
    smoke.Attach(window->PresentationSurface());
    const auto custom = smoke.Renderer().GetOutputTransform();
    if (custom.srgb_ || custom.tone_mapping_ != ToneMapping::NEUTRAL || custom.exposure_ != 0.5f) {
        throw std::runtime_error("Surface replacement lost the caller's output transform");
    }
    smoke.Renderer().UseAutomaticOutput();
    until("restored display output", [&] { return smoke.Present(false); });
    verify("restored display output", true);

    if (!model.empty()) {
        SambaPlayback playback(model);
        smoke.Renderer().SetTransparentBackground(true);
        for (unsigned frame = 0; frame < 120; ++frame) {
            until("Samba animation", [&] { return playback.Present(smoke.Renderer(), frame); });
        }
        playback.VerifyPoses(smoke.Renderer());
        if (!captures.empty()) {
            playback.SavePoses(smoke.Renderer(), captures);
        }
        std::cout << "NXR_SAMBA_HOST_PASSED submitted=120\n";
    }
    smoke.Detach();
    const auto backend = smoke.SelectedBackend() == Backend::METAL   ? "metal"
                         : smoke.SelectedBackend() == Backend::GLES  ? "gles"
                         : smoke.SelectedBackend() == Backend::D3D12 ? "d3d12"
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

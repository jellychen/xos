/**
 * @file wayland-configure-client.cc
 * @brief Measures a virtualized list while a private compositor resizes the native window.
 */

#include "wayland-configure-scenario.h"

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/container/list-view.h"
#include "ui/view/controller/canvas-view.h"
#include "ui/view/controller/label.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <sys/resource.h>

#include <iomanip>
#include <iostream>
#include <span>
#include <string>

namespace XOS::UI {
namespace {

/**
 * @brief Report percentiles of one measured phase of the resize sequence.
 * @param phase Phase name for benchmark output.
 * @param times Recorded wall times in milliseconds.
 */
void PrintResizePhase(std::string_view phase, std::span<double> times) {
    std::ranges::sort(times);
    std::cout << phase << " (" << times.size() << ", ms) p50 " << times[times.size() / 2] << " p95 "
              << times[(times.size() * 95 + 99) / 100 - 1] << " max " << times.back() << '\n';
}

}

/**
 * @brief Verify burst coalescing, held-buffer recovery and 80 resizes of a 50,000-row list.
 * @param renderer Requested renderer. The v3 protocol fixture supports only CPU submission.
 * @return True when the server sequence and native frame callback complete.
 */
bool CheckWaylandConfigure(RenderMode renderer) {
    using namespace std::chrono_literals;
    using namespace Test;
    auto app = Application::Create(BackendKind::WAYLAND);
    if (!app) {
        return false;
    }
    auto window = app->OpenWindow(
        {.title_ = "NXR Wayland resize test", .vsync_ = false, .render_mode_ = renderer});
    auto root   = std::make_shared<ElementGroup>();
    auto marker = std::make_shared<CanvasView>();
    auto list   = std::make_shared<ListView>();
    if (!marker->SetAttribute("height", "32") || !list->SetAttribute("flex-grow", "1") ||
        !root->AddChild(marker) || !root->AddChild(list) ||
        !list->SetMeasuredItems(
            50000,
            32,
            [] {
                auto label = std::make_shared<Label>();
                static_cast<void>(label->SetAttribute("wrap", "true"));
                static_cast<void>(label->SetAttribute("padding", "5"));
                return label;
            },
            [](Element& row, std::size_t index) {
                auto& label = static_cast<Label&>(row);
                auto  text  = "Record " + std::to_string(index + 1);
                if (index % 2 == 0) {
                    text.append(". A long note that wraps when the list is resized. ");
                    text.append(100, 'm');
                }
                label.SetText(text);
            })) {
        return false;
    }
    list->ScrollToIndex(25000);
    auto host = ElementHost::Attach(window, root);
    if (!host) {
        return false;
    }

    std::array<double, kConfigureResizeSteps> resize{};
    std::array<double, kConfigureResizeSteps> acquire{};
    std::array<double, kConfigureResizeSteps> submit{};
    std::array<double, kConfigureResizeSteps> readback{};
    std::size_t                               draws      = 0;
    std::size_t                               submitted  = 0;
    std::size_t                               peakRows   = 0;
    double                                    recoveryMs = 0;
    bool                                      tick       = false;
    bool                                      valid      = true;
    marker->SetDrawHandler([&](SkCanvas& canvas, const SkRect& bounds) {
        SkPaint paint;
        paint.setColor(GetConfigureMarker(draws++));
        canvas.drawRect(bounds, paint);
    });
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (submitted == kConfigureFrames) {
            return;
        }
        const auto  expected = GetConfigureSize(submitted);
        const auto& metrics  = frame.metrics_;
        const auto  bounds   = root->GetBounds();
        peakRows             = std::max(peakRows, list->GetRealizedCount());
        valid                = draws == submitted + 1 && metrics.scale_ == expected.scale_ &&
                metrics.pixel_width_ == expected.width_ * expected.scale_ &&
                metrics.pixel_height_ == expected.height_ * expected.scale_ &&
                bounds.width() == expected.width_ && bounds.height() == expected.height_ &&
                frame.render_mode_ == RenderMode::CPU &&
                frame.gpu_readback_ == Window::Clock::duration::zero() &&
                list->GetRealizedCount() > 0 && peakRows < 64;
        const auto millis = [](Window::Clock::duration duration) {
            return std::chrono::duration<double, std::milli>(duration).count();
        };
        if (submitted == kConfigureWarmup.size() - 1) {
            valid =
                valid && frame.geometry_changed_ && *frame.geometry_changed_ <= frame.draw_started_;
            if (valid) {
                recoveryMs = millis(frame.submitted_ - *frame.geometry_changed_);
                // The server starts its hold after acknowledging this geometry.
                valid = recoveryMs >= kConfigureHoldMs - 2;
            }
        }
        if (submitted >= kConfigureWarmup.size()) {
            const auto sample = submitted - kConfigureWarmup.size();
            valid =
                valid && frame.geometry_changed_ && *frame.geometry_changed_ <= frame.draw_started_;
            if (valid) {
                resize[sample]   = millis(frame.submitted_ - *frame.geometry_changed_);
                acquire[sample]  = millis(frame.surface_ready_ - frame.draw_started_);
                submit[sample]   = millis(frame.submitted_ - frame.draw_finished_);
                readback[sample] = millis(frame.gpu_readback_);
            }
        }
        if (++submitted == kConfigureFrames && valid) {
            valid = window->RequestDisplayTick([&](Window::Clock::time_point) { tick = true; });
        }
    });

    const auto deadline = Window::Clock::now() + 12s;
    while (valid && !tick && Window::Clock::now() < deadline && app->Pump(20ms)) {
    }
    window->SetFrameSubmissionCallback({});
    marker->SetDrawHandler({});
    window->Close();
    if (!tick || !valid || submitted != kConfigureFrames) {
        std::cerr << "Wayland configure sequence failed after " << submitted << " submissions and "
                  << draws << " draw calls\n";
        return false;
    }
    std::cout << "Wayland resize, " << (renderer == RenderMode::GPU ? "GPU requested, CPU fallback" : "CPU")
              << ", 50000 rows, peak " << peakRows << " realized\n"
              << std::fixed << std::setprecision(2);
    std::cout << "Configure receipt to first released-buffer submission (ms) " << recoveryMs
              << '\n';
    PrintResizePhase("Configure receipt to submit", resize);
    PrintResizePhase("Drawable acquisition", acquire);
    PrintResizePhase("Backend submission", submit);
    PrintResizePhase("GPU readback", readback);
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        std::cout << "Peak process resident size (MiB) " << usage.ru_maxrss / 1024.0 << '\n';
    }
    return true;
}

}

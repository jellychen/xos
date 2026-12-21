/**
 * @file wayland-configure-client.cc
 * @brief Measures a virtualized list while a private compositor resizes the native window.
 */

#include "wayland-configure-scenario.h"

#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/container/list-view.h"
#include "ui/view/controller/basic/canvas.h"
#include "ui/view/controller/basic/label.h"

#include "include/core/SkBlendMode.h"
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

/**
 * @brief Verify contact, release, interruption and clamping on real Wayland callbacks.
 * @param app Native event pump.
 * @param window Configured window used by the pointer fixture.
 * @param list Existing list whose geometry was validated by the resize fixture.
 * @return True when the native gesture reaches and stops its intended scroll container.
 */
bool CheckNativeScroll(Application& app, Window& window, ListView& list) {
    using namespace std::chrono_literals;
    using namespace Test;
    if (!list.SetRowHeight(kScrollRowHeight) ||
        !list.SetItems(
            kConfigureRows,
            [] { return std::make_shared<Label>(); },
            [](Element& row, std::size_t index) {
                static_cast<Label&>(row).SetText(std::to_string(index + 1));
            })) {
        return false;
    }
    window.SetVSyncEnabled(true);
    list.ScrollToIndex(kConfigureRows / 2);
    std::size_t paced = 0;
    std::size_t peak  = 0;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        paced += frame.display_paced_;
        peak = std::max(peak, list.GetRealizedCount());
    });
    const auto wait = [&](const char* phase, const auto& ready) {
        const auto deadline = Window::Clock::now() + 2s;
        while (!ready() && Window::Clock::now() < deadline && app.Pump(20ms)) {
        }
        if (!ready()) {
            std::cerr << "Wayland native scroll stalled at " << phase << ", offset "
                      << list.GetScrollOffset() << ", paced submissions " << paced << '\n';
            return false;
        }
        return true;
    };
    const auto check = [&] {
        const auto contact = list.GetScrollOffset() + 2 * kFingerStep;
        window.SetTitle("scroll:contact");
        if (!wait("direct contact", [&] { return list.GetScrollOffset() == contact; }) ||
            list.IsScrollAnimating()) {
            return false;
        }

        const auto beforeRelease = paced;
        window.SetTitle("scroll:release");
        if (!wait(
                "paced fling after leaving the list",
                [&] { return paced > beforeRelease && list.GetScrollOffset() > contact; }) ||
            !list.IsScrollAnimating()) {
            return false;
        }
        window.SetTitle("scroll:interrupt");
        if (!wait("native press interrupts the fling", [&] { return !list.IsScrollAnimating(); }) ||
            list.GetScrollOffset() >= contact + kFingerStep * 10) {
            return false;
        }
        const auto stopped = list.GetScrollOffset();
        bool       tick    = false;
        if (!window.RequestDisplayTick([&](Window::Clock::time_point) { tick = true; }) ||
            !wait("clock after interruption", [&] { return tick; }) ||
            list.GetScrollOffset() != stopped) {
            return false;
        }

        const auto renewed = stopped + 2 * kFingerStep;
        window.SetTitle("scroll:restart");
        if (!wait("new contact", [&] { return list.GetScrollOffset() == renewed; })) {
            return false;
        }
        const auto beforeReplacement = paced;
        window.SetTitle("scroll:restart-release");
        if (!wait(
                "paced second fling",
                [&] { return paced > beforeReplacement && list.GetScrollOffset() > renewed; }) ||
            !list.IsScrollAnimating()) {
            return false;
        }
        window.SetTitle("scroll:replace");
        if (!wait(
                "contact outside the list interrupts inertia",
                [&] { return !list.IsScrollAnimating(); }) ||
            list.GetScrollOffset() >= renewed + kFingerStep * 10) {
            return false;
        }

        const auto limit = kConfigureRows * kScrollRowHeight - list.GetBounds().height();
        list.ScrollTo(limit - 2 * kFingerStep - 3);
        window.SetTitle("scroll:edge");
        if (!wait(
                "contact near the final row",
                [&] { return list.GetScrollOffset() == limit - 3; }) ||
            list.IsScrollAnimating()) {
            return false;
        }
        const auto beforeClamp = paced;
        window.SetTitle("scroll:edge-release");
        return wait(
                   "fling stops at the final row",
                   [&] {
                       return paced > beforeClamp && list.GetScrollOffset() == limit &&
                              !list.IsScrollAnimating();
                   }) &&
               peak > 0 && peak < 64;
    };
    const bool passed = check();
    window.SetFrameSubmissionCallback({});
    if (passed) {
        std::cout << "Wayland finger inertia passed, " << paced << " paced submissions, peak "
                  << peak << " realized rows\n";
        window.SetTitle("scroll:done");
        app.Pump(20ms);
    }
    return passed;
}
}

/**
 * @brief Verify burst coalescing, held-buffer recovery and 80 resizes of a 50,000-row list.
 * @param renderer Requested renderer. The v3 protocol fixture supports only CPU submission.
 * @param layered True to exercise premultiplied alpha through the Wayland shared buffer.
 * @param fractional True to check per-surface scaling during and after resize.
 * @return True when the server sequence and native frame callback complete.
 */
bool CheckWaylandConfigure(RenderMode renderer, bool layered, bool fractional) {
    using namespace std::chrono_literals;
    using namespace Test;
    auto app = Application::Create(BackendKind::WAYLAND);
    if (!app) {
        return false;
    }
    auto window = app->OpenWindow(
        {.title_       = "NXR Wayland resize test",
         .vsync_       = false,
         .layered_     = layered,
         .render_mode_ = renderer});
    auto root   = std::make_shared<ElementGroup>();
    auto marker = std::make_shared<CanvasView>();
    auto list   = std::make_shared<ListView>();
    auto corner = std::make_shared<CanvasView>();
    if (!marker->SetAttribute("height", "32") || !list->SetAttribute("flex-grow", "1") ||
        !corner->SetAttribute("position", "absolute") || !corner->SetAttribute("right", "0") ||
        !corner->SetAttribute("bottom", "0") || !corner->SetAttribute("width", "8") ||
        !corner->SetAttribute("height", "8") || !root->AddChild(marker) || !root->AddChild(list) ||
        !root->AddChild(corner) ||
        !list->SetMeasuredItems(
            kConfigureRows,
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
        paint.setColor(GetConfigureMarker(draws++, layered));
        canvas.drawRect(bounds, paint);
    });
    corner->SetDrawHandler([&](SkCanvas& canvas, const SkRect& bounds) {
        SkPaint paint;
        paint.setColor(GetConfigureMarker(submitted, layered));
        // The marker belongs to the frame even where list contents under it are opaque.
        paint.setBlendMode(SkBlendMode::kSrc);
        canvas.drawRect(bounds, paint);
    });
    const auto frameCount = GetConfigureFrameCount(fractional);
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (submitted == frameCount) {
            return;
        }
        const auto  expected = GetConfigureSize(submitted);
        const auto  units    = GetConfigureScaleUnits(submitted, fractional);
        const auto& metrics  = frame.metrics_;
        const auto  bounds   = root->GetBounds();
        peakRows             = std::max(peakRows, list->GetRealizedCount());
        valid                = draws == submitted + 1 && metrics.scale_ == units / 120.f &&
                metrics.pixel_width_ == GetConfigurePixels(expected.width_, units) &&
                metrics.pixel_height_ == GetConfigurePixels(expected.height_, units) &&
                metrics.GetLogicalWidth() == expected.width_ &&
                metrics.GetLogicalHeight() == expected.height_ && bounds.width() == expected.width_ &&
                bounds.height() == expected.height_ && frame.geometry_changed_ &&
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
        if (submitted >= kConfigureWarmup.size() && submitted < kConfigureFrames) {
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
        if (++submitted == frameCount && valid) {
            valid = window->RequestDisplayTick([&](Window::Clock::time_point) { tick = true; });
        }
    });

    const auto deadline = Window::Clock::now() + 12s;
    while (valid && !tick && Window::Clock::now() < deadline && app->Pump(20ms)) {
    }
    window->SetFrameSubmissionCallback({});
    marker->SetDrawHandler({});
    corner->SetDrawHandler({});
    if (!tick || !valid || submitted != frameCount) {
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
    if (fractional) {
        std::cout << "Wayland preferred scale changes without xdg configure passed\n";
    }
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        std::cout << "Peak process resident size (MiB) " << usage.ru_maxrss / 1024.0 << '\n';
    }
    const bool scrolled = CheckNativeScroll(*app, *window, *list);
    window->Close();
    return scrolled;
}
}

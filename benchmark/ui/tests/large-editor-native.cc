/**
 * @file large-editor-native.cc
 * @brief Measures a five-million-character editor on the native window frame loop.
 */

#include "../large-editor-document.h"

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <string_view>

namespace XOS::UI {

/**
 * @brief Measure scroll submissions and verify the window uses the requested renderer.
 * @param app Native desktop session on the current thread.
 * @param mode Required renderer of every measured frame.
 * @param document Empty for numbered lines or "single-paragraph" for one wrapped paragraph.
 * @return True when the native window submits every frame and the caret tracks the viewport.
 */
bool CheckNativeLargeEditor(Application& app, RenderMode mode, std::string_view document) {
    using namespace std::chrono_literals;
    constexpr std::size_t kSamples = 120;
    const auto            window   = app.OpenWindow(
        {.title_       = "NXR 5M editor frame check",
                      .width_       = 900,
                      .height_      = 620,
                      .render_mode_ = mode});
    const auto field = std::make_shared<TextField>();
    const auto host  = ElementHost::Attach(window, field);
    if (!host || !field->SetMultiline(true) ||
        !field->SetAttribute("max-length", Benchmark::kExtendedEditorCapacity) ||
        !field->SetText(
            Benchmark::BuildLargeEditorDocument(document, Benchmark::kExtendedEditorLines).text_) ||
        !field->RequestFocus()) {
        return false;
    }

    const auto units = host->QueryTextInputState(TextInputQuery::SUMMARY).text_length_;
    field->SetSelection(units, units);
    std::size_t     submissions = 0;
    FrameSubmission last;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        last = frame;
        ++submissions;
    });
    const auto nextFrame = [&](std::chrono::seconds timeout) {
        const auto before   = submissions;
        const auto deadline = Window::Clock::now() + timeout;
        while (submissions == before && Window::Clock::now() < deadline && app.Pump(8ms)) {
        }
        return submissions > before && last.render_mode_ == mode &&
               last.gpu_readback_ == Window::Clock::duration::zero();
    };
    const auto firstStart = Window::Clock::now();
    bool       good       = nextFrame(10s);
    const auto firstDraw  = last.submitted_ - firstStart;
    const auto caret      = host->QueryTextInputState(TextInputQuery::CARET);
    good &= caret.caret_ == units && caret.height_ > 0 && caret.y_ <= 620;
    if (!good) {
        std::cerr << "Initial editor frame " << submissions << ", caret " << caret.caret_ << " of "
                  << units << " at y " << caret.y_ << ", height " << caret.height_ << ", renderer "
                  << (last.render_mode_ == RenderMode::GPU ? "GPU" : "CPU") << '\n';
    }

    const auto milliseconds = [](Window::Clock::duration duration) {
        return std::chrono::duration<double, std::milli>(duration).count();
    };
    std::array<double, kSamples> sentToFrame{};
    std::array<double, kSamples> frameInterval{};
    std::size_t                  nativeFrames = 0;
    const auto                   begin        = last.submitted_;
    for (std::size_t sample = 0; good && sample < kSamples; ++sample) {
        const auto   previous = last.submitted_;
        const auto   dispatch = Window::Clock::now();
        PointerEvent scroll{PointerEvent::Type::SCROLL, 24, 24};
        scroll.scroll_y_ = -205;
        host->OnPointer(scroll);
        good = nextFrame(2s);
        nativeFrames += last.display_paced_;
        sentToFrame[sample]   = milliseconds(last.submitted_ - dispatch);
        frameInterval[sample] = milliseconds(last.submitted_ - previous);
    }
    const auto elapsed = milliseconds(last.submitted_ - begin);
    const auto end     = host->QueryTextInputState(TextInputQuery::CARET);
    good &= end.caret_ == units && end.y_ > 620 && nativeFrames == kSamples;
    if (good) {
        std::ranges::sort(sentToFrame);
        std::ranges::sort(frameInterval);
        constexpr auto kP95 = kSamples * 95 / 100 - 1;
        std::cout << "5M native editor " << (document.empty() ? "segmented" : "single-paragraph")
                  << " " << (mode == RenderMode::GPU ? "GPU" : "CPU") << " "
                  << last.metrics_.pixel_width_ << "x" << last.metrics_.pixel_height_ << " @ "
                  << last.metrics_.refresh_hz_ << " Hz, " << kSamples * 1000 / elapsed
                  << " submits/s\n"
                  << "First submission (ms) " << milliseconds(firstDraw) << '\n'
                  << "Scroll dispatch to submit (ms) p95 " << sentToFrame[kP95] << " max "
                  << sentToFrame.back() << '\n'
                  << "Submit interval (ms) p95 " << frameInterval[kP95] << " max "
                  << frameInterval.back() << '\n';
    } else {
        std::cerr << "5M native editor completed " << nativeFrames << " display-paced samples\n";
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    return good;
}

}

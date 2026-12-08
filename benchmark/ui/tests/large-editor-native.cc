/**
 * @file large-editor-native.cc
 * @brief Measures a five-million-character editor on the native window frame loop.
 */

#include "../large-editor-document.h"
#include "../sublime-editor-document.h"

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numeric>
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

namespace {

/**
 * @brief Record GPU frame intervals while repeated wheel steps move a large source document.
 * @param app Current AppKit, Win32 or Linux application.
 * @param window Window already attached to the editor host.
 * @param host Element host receiving the normalized wheel deltas.
 * @param editor Focused C++ source editor.
 * @return True when the native renderer submitted multiple frames per wheel interval.
 */
bool MeasureEditorWheelBurst(
    Application&   app,
    Window&        window,
    ElementHost&   host,
    SublimeEditor& editor) {
    using namespace std::chrono_literals;
    const auto document = Benchmark::BuildCppEditorDocument();
    if (!editor.SetAttribute("language", "cpp") || !editor.SetText(document)) {
        return false;
    }
    editor.SetSmoothScrolling(true);
    editor.SetSelection(0, 0);

    constexpr int       kSteps  = 40;
    constexpr auto      kPeriod = 44ms;
    std::vector<double> intervals;
    std::vector<double> drawing;
    intervals.reserve(kSteps * 4);
    drawing.reserve(kSteps * 4);
    std::optional<Window::Clock::time_point> previous;
    float                                    refresh      = 0;
    const auto                               milliseconds = [](auto duration) {
        return std::chrono::duration<double, std::milli>(duration).count();
    };
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (!frame.display_paced_ || frame.render_mode_ != RenderMode::GPU) {
            return;
        }
        if (previous) {
            intervals.push_back(milliseconds(frame.submitted_ - *previous));
        }
        previous = frame.submitted_;
        refresh  = frame.metrics_.refresh_hz_;
        drawing.push_back(milliseconds(frame.draw_finished_ - frame.surface_ready_));
    });

    PointerEvent wheel{PointerEvent::Type::SCROLL, 150, 120};
    wheel.scroll_y_      = 120;
    wheel.scroll_source_ = PointerEvent::ScrollSource::WHEEL;
    const auto begin     = Window::Clock::now();
    bool       alive     = true;
    for (int step = 0; step < kSteps && alive; ++step) {
        host.OnPointer(wheel);
        const auto deadline = begin + kPeriod * (step + 1);
        while (alive && Window::Clock::now() < deadline) {
            alive = app.Pump(4ms);
        }
    }
    window.SetFrameSubmissionCallback({});
    if (!alive || intervals.size() < kSteps || drawing.empty()) {
        std::cerr << "Editor wheel burst submitted " << drawing.size() << " paced frames\n";
        return false;
    }

    const auto elapsed = std::accumulate(intervals.begin(), intervals.end(), 0.0);
    std::ranges::sort(intervals);
    std::ranges::sort(drawing);
    const auto p95 = [](const auto& values) { return values[(values.size() * 95 + 99) / 100 - 1]; };
    std::cout << "C++ wheel burst: " << document.size() << " characters at " << refresh << " Hz, "
              << intervals.size() * 1000 / elapsed << " submissions/s, interval p95 "
              << p95(intervals) << " ms (max " << intervals.back() << " ms), paint p95 "
              << p95(drawing) << " ms\n";
    return true;
}

}

/**
 * @brief Exercise coarse and fractional wheel damping and native momentum on display frames.
 * @param app Current native application on the UI thread.
 * @return True when wheel motion progresses and settles, and precise deltas remain direct.
 */
bool CheckNativeEditorScroll(Application& app) {
    using namespace std::chrono_literals;
    const auto window = app.OpenWindow(
        {.title_       = "Editor scroll check",
         .width_       = 620,
         .height_      = 440,
         .render_mode_ = RenderMode::GPU});
    const auto editor = std::make_shared<SublimeEditor>();
    const auto host   = ElementHost::Attach(window, editor);
    if (!host) {
        return false;
    }
    // A fixed-line fixture gives an exact expected offset independently of text shaping.
    std::string text;
    for (int line = 0; line < 500; ++line) {
        text += "One line of source.\n";
    }
    if (!editor->SetText(text)) {
        return false;
    }
    editor->SetSelection(0, 0);
    if (!editor->RequestFocus()) {
        return false;
    }

    const auto      caretY   = [&] { return host->QueryTextInputState(TextInputQuery::CARET).y_; };
    bool            ready    = false;
    bool            sampling = false;
    bool            intermediate  = false;
    bool            reachedTarget = false;
    float           first         = 0;
    float           expected      = 0;
    constexpr float kTolerance    = 0.5f;
    constexpr float kSettled      = 0.01f;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        ready = frame.render_mode_ == RenderMode::GPU;
        if (sampling && frame.display_paced_) {
            const auto travelled = first - caretY();
            intermediate |= travelled > kTolerance && travelled < expected - kTolerance;
            reachedTarget |= std::abs(travelled - expected) <= kSettled;
        }
    });
    const auto pumpUntil = [&](const bool& condition) {
        const auto deadline = Window::Clock::now() + 3s;
        while (!condition && Window::Clock::now() < deadline && app.Pump(8ms)) {
        }
        return condition;
    };

    using Source          = PointerEvent::ScrollSource;
    const auto checkWheel = [&](Source source, float step) {
        first         = caretY();
        sampling      = true;
        expected      = step;
        intermediate  = false;
        reachedTarget = false;
        PointerEvent wheel{PointerEvent::Type::SCROLL, 150, 120};
        wheel.scroll_y_      = step;
        wheel.scroll_source_ = source;
        host->OnPointer(wheel);
        const bool passed =
            std::abs(caretY() - first) <= kTolerance && pumpUntil(reachedTarget) && intermediate;
        sampling = false;
        return passed;
    };

    constexpr float kStep = 120;
    bool passed = pumpUntil(ready) && window->HasVSync() && checkWheel(Source::WHEEL, kStep) &&
                  checkWheel(Source::WHEEL_FRACTION, 12);
    if (passed) {
        PointerEvent wheel{PointerEvent::Type::SCROLL, 150, 120};
        wheel.scroll_y_      = kStep;
        wheel.scroll_source_ = Source::WHEEL;

        auto precise           = wheel;
        precise.scroll_source_ = Source::PRECISE;
        precise.scroll_y_      = 18;
        auto y                 = caretY();
        host->OnPointer(precise);
        passed &= std::abs(y - caretY() - 18) <= kTolerance;

        auto momentum           = precise;
        momentum.scroll_source_ = Source::MOMENTUM;
        y                       = caretY();
        host->OnPointer(momentum);
        passed &= std::abs(y - caretY() - 18) <= kTolerance;
        editor->SetSmoothScrolling(false);
        y = caretY();
        host->OnPointer(momentum);
        passed &= std::abs(y - caretY()) <= kTolerance;
        host->OnPointer(wheel);
        passed &= std::abs(y - caretY() - kStep) <= kTolerance;
    }

    if (passed) {
        passed = MeasureEditorWheelBurst(app, *window, *host, *editor);
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    return passed;
}
}

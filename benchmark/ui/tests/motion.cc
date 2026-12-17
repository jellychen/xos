/**
 * @file motion.cc
 * @brief Verify the UI clock, reversible panes and pixel alignment, optionally on a live surface.
 */

#include "ui/animation/frame-clock.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/base/hairline.h"
#include "ui/view/container/sliding-pane.h"
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
#include "ui/view/controller/basic/label.h"
#endif
#include <include/core/SkCanvas.h>
#include <include/core/SkSurface.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>
#include <vector>

namespace {
using namespace XOS::UI;
using namespace std::chrono_literals;

/**
 * @brief Report the failed condition even in optimized builds.
 * @param ok Expected result.
 * @param line Source line.
 */
void Require(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "UI motion test failed at line %d\n", line);
        std::abort();
    }
}

#define CHECK_MOTION(test) Require((test), __LINE__)

/**
 * @brief In-memory presenter that lets the test control when to paint.
 */
class SurfaceWindow final : public Window {
public:

    SurfaceWindow()
        : Window(WindowOptions{.width_ = 480, .height_ = 240, .render_mode_ = RenderMode::CPU}) {
    }

private:

    void SetNativeTitle(std::string_view) override {
    }

    WindowMetrics GetNativeMetrics() const noexcept override {
        return {960, 480, 2, 60};
    }

    bool HasNativeVSync() const noexcept override {
        return true;
    }

    bool Present(const SkPixmap&) override {
        return true;
    }

    void DestroyNative() noexcept override {
    }
};

/**
 * @brief A resize exposure cannot fast-forward or rewind the view before its next tick.
 */
void TestClock() {
    const auto base = Window::Clock::time_point{} + 3s;
    for (unsigned rate : {60, 90, 120, 144}) {
        Detail::FrameClock clock;
        const auto         interval = std::chrono::microseconds(1000000 / rate);
        for (int index = 0; index < 200; ++index) {
            const auto tick = base + index * interval;
            CHECK_MOTION(clock.Sample(tick, tick + 5ms, true) == tick);
            CHECK_MOTION(clock.Sample({}, tick + interval + 1ms, true) == tick);
            CHECK_MOTION(clock.Sample(tick - interval, tick + interval + 2ms, true) == tick);
        }
        CHECK_MOTION(clock.Sample({}, base + 5s, true) == base + 5s);
        CHECK_MOTION(clock.Sample({}, base + 6s, false) == base + 6s);
    }
    std::puts("PASS 60/90/120/144 Hz, extra paints, late ticks and fallback");
}

/**
 * @brief Verify a moving viewport against its fixed-size child and flexible sibling.
 */
void TestPane() {
    auto window  = std::make_shared<SurfaceWindow>();
    auto pane    = std::make_shared<SlidingPane>(120, true);
    auto root    = std::make_shared<ElementGroup>();
    auto inside  = std::make_shared<ElementGroup>();
    auto sibling = std::make_shared<ElementGroup>();
    root->SetSize("100%", "100%");
    root->SetAttribute("flex-direction", "row");
    inside->SetSize("120", "100%");
    inside->SetAttribute("position", "absolute");
    inside->SetAttribute("right", "0");
    sibling->SetAttribute("flex-grow", "1");
    CHECK_MOTION(root->AddChild(pane) && root->AddChild(sibling) && pane->AddChild(inside));
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(960, 480));
    CHECK_MOTION(host && surface);
    surface->getCanvas()->scale(2, 2);
    float edge      = -1;
    bool  presented = true;
    pane->SetOnExtentChanged([&](float next) { edge = next; });
    pane->SetOnPresentationChanged([&](bool show) { presented = show; });
    const auto draw = [&] {
        host->Draw(*surface->getCanvas(), {960, 480, 2, 60});
        CHECK_MOTION(sibling->GetBounds().left() == edge && sibling->GetBounds().right() == 480);
        if (pane->IsVisible()) {
            CHECK_MOTION(inside->GetBounds().width() == 120);
            CHECK_MOTION(inside->GetBounds().right() == edge);
        }
    };
    draw();
    pane->Show(false, true);
    std::this_thread::sleep_for(40ms);
    draw();
    CHECK_MOTION(edge > 0 && edge < 120 && pane->IsAnimating() && presented);
    const auto partial = edge;
    pane->Show(true, true);
    CHECK_MOTION(edge == partial);
    std::this_thread::sleep_for(25ms);
    draw();
    CHECK_MOTION(edge >= partial);
    pane->Show(true, false);
    draw();
    CHECK_MOTION(edge == 120 && !pane->IsAnimating() && presented);
    pane->Show(false, false);
    draw();
    CHECK_MOTION(edge == 0 && !pane->IsVisible() && !presented);
    pane->Show(true, true);
    pane->SetAvailable(false);
    CHECK_MOTION(!pane->IsVisible() && !pane->IsAnimating());
    pane->SetAvailable(true);
    draw();
    CHECK_MOTION(edge == 120 && pane->IsVisible());
    pane->SetOnPresentationChanged({});
    pane->SetOnExtentChanged({});
    std::puts("PASS moving edge, content size, reversal, reduced motion and suspension");
}

/** @brief Reflow a sidebar while a compensating toolbar inset keeps a marker stationary. */
void TestReflow() {
    auto window = std::make_shared<SurfaceWindow>();
    auto root   = std::make_shared<ElementGroup>();
    auto pane   = std::make_shared<ElementGroup>();
    auto body   = std::make_shared<ElementGroup>();
    auto marker = std::make_shared<Element>();
    CHECK_MOTION(root->SetAttribute("flex-direction", "row") &&
                 body->SetAttribute("flex-grow", "1") && marker->SetSize({4, 8}) &&
                 root->AddChild(pane) && root->AddChild(body) && body->AddChild(marker));
    pane->SetBackground(SK_ColorRED);
    body->SetBackground(SK_ColorBLUE);
    marker->SetBackground(SK_ColorGREEN);
    const auto host = ElementHost::Attach(window, root);
    CHECK_MOTION(host != nullptr);
    for (const auto scale : {2.f, 1.f, 1.25f, 1.5f, 3.f}) {
        const int width  = 160 * scale;
        const int height = 16 * scale;
        auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
        auto& canvas = *surface->getCanvas();
        canvas.scale(scale, scale);
        for (int step = 0; step <= 128; ++step) {
            // Advance one physical pixel per sample and reverse without changing the viewport.
            const int edge = 12 + std::min(step, 128 - step);
            const float extent = (edge + .25f) / scale;
            pane->EditLayout([&](YGNodeRef node) { YGNodeStyleSetWidth(node, extent); });
            body->EditLayout([&](YGNodeRef node) { YGNodeStyleSetPadding(node, YGEdgeLeft, 96 - extent); });
            canvas.clear(SK_ColorWHITE);
            host->Draw(canvas, {width, height, scale, 120});
            const auto page = body->GetBounds();
            CHECK_MOTION(std::abs(pane->GetBounds().right() * scale - edge) < .001f);
            CHECK_MOTION(std::abs(page.left() * scale - edge) < .001f);
            CHECK_MOTION(std::abs(page.right() * scale - width) < .001f);
            CHECK_MOTION(std::abs(page.left() + marker->GetBounds().left() - 96) < .001f);
            SkPixmap pixels;
            CHECK_MOTION(surface->peekPixels(&pixels));
            CHECK_MOTION(pixels.getColor(edge - 1, 1) == SK_ColorRED);
            CHECK_MOTION(pixels.getColor(edge, 1) == SK_ColorBLUE);
            CHECK_MOTION(pixels.getColor(96 * scale - 1, 1) == SK_ColorBLUE);
            CHECK_MOTION(pixels.getColor(96 * scale, 1) == SK_ColorGREEN);
        }
    }
    std::puts("PASS single-pixel reflow, stationary toolbar and exact seam at five scales");
}

/** @brief The logical viewport can stay fixed across a change of backing scale. */
void TestDisplayChange() {
    auto window = std::make_shared<SurfaceWindow>();
    auto root   = std::make_shared<ElementGroup>();
    auto marker = std::make_shared<Element>();
    CHECK_MOTION(marker->SetSize({90.5f, 56.5f}) && root->AddChild(marker));
    auto host = ElementHost::Attach(window, root);
    CHECK_MOTION(host != nullptr);
    for (const auto metrics : {WindowMetrics{161, 65, 1, 60},
                               WindowMetrics{322, 130, 2, 60},
                               WindowMetrics{202, 82, 1.25f, 60, 161, 65},
                               WindowMetrics{161, 65, 1, 60}}) {
        const int width   = metrics.pixel_width_;
        const int height  = metrics.pixel_height_;
        const float sx    = width / 161.f;
        const float sy    = height / 65.f;
        auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
        CHECK_MOTION(surface != nullptr);
        surface->getCanvas()->scale(sx, sy);
        host->Draw(*surface->getCanvas(), metrics);
        const auto box = marker->GetBounds();
        CHECK_MOTION(std::abs(box.right() * sx - std::round(90.5f * sx)) < .001f);
        CHECK_MOTION(std::abs(box.bottom() * sy - std::round(56.5f * sy)) < .001f);
    }
    std::puts("PASS unchanged viewport across displays and independently rounded buffer axes");
}

#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
/** @brief Find a real line break with the system font, then move only the parent. */
void TestTextReflow() {
    struct Caption final : Label {
        using Label::Label;
        using Label::MeasureContentForWidth;
    };
    auto window  = std::make_shared<SurfaceWindow>();
    auto root    = std::make_shared<ElementGroup>();
    auto toolbar = std::make_shared<ElementGroup>();
    auto caption = std::make_shared<Caption>("alpha beta");
    CHECK_MOTION(caption->SetAttribute("wrap", "true") && root->AddChild(toolbar) &&
                 toolbar->AddChild(caption));
    const auto host = ElementHost::Attach(window, root);
    CHECK_MOTION(host != nullptr);
    const auto single = caption->MeasureContentForWidth(200).height();
    int width = 200;
    while (width > 1 && caption->MeasureContentForWidth(width - 1).height() == single) {
        --width;
    }
    CHECK_MOTION(width > 1 && single > 0 && caption->SetSize({width - .75f, 64}));
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(224, 64));
    CHECK_MOTION(surface != nullptr);
    auto& canvas = *surface->getCanvas();
    int initial = -1;
    for (int step = 0; step <= 16; ++step) {
        toolbar->EditLayout([&](YGNodeRef node) {
            YGNodeStyleSetPosition(node, YGEdgeLeft, step / 8.f);
        });
        canvas.clear(SK_ColorWHITE);
        host->Draw(canvas, {224, 64, 1, 60});
        SkPixmap pixels;
        CHECK_MOTION(surface->peekPixels(&pixels));
        int first = 64;
        for (int y = 0; y < first; ++y) {
            for (int x = 0; x < pixels.width(); ++x) {
                if (pixels.getColor(x, y) != SK_ColorWHITE) {
                    first = y;
                    break;
                }
            }
        }
        if (!step) {
            initial = first;
        }
        CHECK_MOTION(first < 64 && first == initial);
    }
    std::puts("PASS stationary text baseline at a wrap threshold during fractional motion");
}
#endif

/** @brief Read one scanline after the animated layout has painted its last child. */
class EdgeProbe final : public Element {
public:
    float extent_ = 0;
    int   samples_ = 0;

private:
    void OnDraw(SkCanvas& canvas, const SkRect&) override {
        const float scale = canvas.getTotalMatrix().getScaleX();
        const int edge    = std::lround(extent_ * scale);
        const int start   = std::lround(96 * scale);
        const int end     = std::lround(100 * scale);
        const auto info   = SkImageInfo::MakeN32Premul(end + 1, 1);
        row_.resize(info.width());
        // This readback is confined to the correctness test, never the frame benchmark.
        const SkPixmap pixels(info, row_.data(), info.minRowBytes());
        CHECK_MOTION(canvas.readPixels(pixels, 0, 1));
        for (int x = 0; x <= end; ++x) {
            const auto expected = x < edge ? SK_ColorRED
                                : x >= start && x < end ? SK_ColorGREEN : SK_ColorBLUE;
            CHECK_MOTION(pixels.getColor(x, 0) == expected);
        }
        ++samples_;
    }
    std::vector<SkColor> row_;
};

/** @brief Exercise actual display ticks, including reversals during an unfinished slide. */
void TestNativeReflow(RenderMode mode) {
    auto app = Application::Create();
    CHECK_MOTION(app != nullptr);
    const auto window = app->OpenWindow(
        {.title_ = "UI reflow check", .width_ = 360, .height_ = 160, .render_mode_ = mode});
    CHECK_MOTION(window && window->HasVSync());
    auto root   = std::make_shared<ElementGroup>();
    auto pane   = std::make_shared<SlidingPane>(80, true);
    auto body   = std::make_shared<ElementGroup>();
    auto marker = std::make_shared<Element>();
    auto probe  = std::make_shared<EdgeProbe>();
    CHECK_MOTION(root->SetAttribute("flex-direction", "row") &&
                 body->SetAttribute("flex-grow", "1") && marker->SetSize({4, 8}) &&
                 probe->SetAttribute("position", "absolute") && probe->SetSize("100%", "100%") &&
                 root->AddChild(pane) && root->AddChild(body) && body->AddChild(marker) &&
                 root->AddChild(probe));
    pane->SetBackground(SK_ColorRED);
    body->SetBackground(SK_ColorBLUE);
    marker->SetBackground(SK_ColorGREEN);
    pane->SetOnExtentChanged([body, probe](float width) {
        probe->extent_ = width;
        body->EditLayout([&](YGNodeRef node) { YGNodeStyleSetPadding(node, YGEdgeLeft, 96 - width); });
    });
    const auto host = ElementHost::Attach(window, root);
    CHECK_MOTION(host != nullptr);
    int submitted = 0;
    int moving    = 0;
    bool growing  = true;
    float last    = 80;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        CHECK_MOTION(frame.render_mode_ == mode && probe->samples_ > submitted);
        CHECK_MOTION(growing ? probe->extent_ >= last : probe->extent_ <= last);
        last = probe->extent_;
        if (frame.display_paced_ && last > 0 && last < 80) {
            ++moving;
        }
        ++submitted;
    });
    const auto until = [&](auto ready) {
        const auto deadline = Window::Clock::now() + 5s;
        while (!ready()) {
            CHECK_MOTION(Window::Clock::now() < deadline && app->Pump(20ms));
        }
    };
    until([&] { return submitted > 0; });
    for (int pass = 0; pass < 6; ++pass) {
        growing = !growing;
        pane->Show(growing, true);
        if (pass == 0) {
            until([&] { return last < 55; });
            CHECK_MOTION(last > 0);
        } else {
            until([&] { return !pane->IsAnimating() && last == (growing ? 80 : 0); });
        }
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    CHECK_MOTION(moving > 0);
    std::printf("PASS native reflow, %d submitted frames, %d intermediate paced frames\n",
                submitted, moving);
}

/**
 * @brief Verify a physical pixel for both orientations on mixed scale displays.
 */
void TestRules() {
    for (float scale : {1.f, 1.25f, 1.5f, 2.f, 3.f}) {
        for (bool vertical : {false, true}) {
            auto rule = std::make_shared<Hairline>(SK_ColorWHITE, vertical);
            rule->SetSize(vertical ? "1" : "16", vertical ? "16" : "1");
            rule->Layout({16, 16});
            auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(48, 48));
            CHECK_MOTION(surface != nullptr);
            auto& canvas = *surface->getCanvas();
            canvas.clear(SK_ColorBLACK);
            canvas.scale(scale, scale);
            rule->Paint(canvas);
            SkPixmap pixels;
            CHECK_MOTION(surface->peekPixels(&pixels));
            CHECK_MOTION(pixels.getColor(0, 0) == SK_ColorWHITE);
            CHECK_MOTION(pixels.getColor(vertical ? 1 : 0, vertical ? 0 : 1) == SK_ColorBLACK);
        }
    }
    std::puts("PASS horizontal and vertical physical separators at five scale factors");
}
}

/** @brief Execute the portable UI motion checks. */
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--native") {
        const std::string_view mode(argv[2]);
        if (mode == "cpu" || mode == "gpu") {
            TestNativeReflow(mode == "cpu" ? RenderMode::CPU : RenderMode::GPU);
            return 0;
        }
    }
    if (argc != 1) {
        std::fprintf(stderr, "Usage: ui_motion_tests [--native cpu|gpu]\n");
        return 1;
    }
    TestClock();
    TestPane();
    TestReflow();
    TestDisplayChange();
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    TestTextReflow();
#endif
    TestRules();
}

/**
 * @file motion.cc
 * @brief Verify the UI clock, reversible panes and separators without a native desktop.
 */

#include "ui/animation/frame-clock.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/base/hairline.h"
#include "ui/view/container/sliding-pane.h"
#include <include/core/SkCanvas.h>
#include <include/core/SkSurface.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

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
int main() {
    TestClock();
    TestPane();
    TestRules();
}

/** Repeat the same two-axis drag on each backend. Each sample waits for its own new drawable. */
#include "boards.h"
#include "ui/backend/application.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace XOS::UI::Sample {
namespace {
using Clock = Window::Clock;
using namespace std::chrono_literals;

struct Phase {
    std::vector<double> ms;
    void Add(Clock::duration value) {
        ms.push_back(std::chrono::duration<double,std::milli>(value).count());
    }
    void Print(const char* name) {
        if (ms.empty()) return;
        std::ranges::sort(ms);
        const auto at = [&](std::size_t p) { return ms[(ms.size()*p+99)/100-1]; };
        std::printf("%-18s n=%zu p50=%.3f p95=%.3f p99=%.3f max=%.3f ms\n",
                    name,ms.size(),at(50),at(95),at(99),ms.back());
    }
};
}

int MeasureResize(Application& app, ElementHost& host, RenderMode renderer) {
    auto window = host.GetWindow();
    host.SetDrawTimingEnabled(true);
    bool valid = true, waiting = false;
    int width = 0, height = 0, count = 0, slow = 0, late = 0;
    Clock::time_point begin;
    Phase surface, layout, paint, present, frame, request;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& f) {
        const auto* elapsed = host.GetLastDrawTiming();
        const auto& m = f.metrics_;
        ++count;
        valid &= m.MatchesFrame(window->GetMetrics()) && f.render_mode_ == renderer && f.gpu_readback_ == Clock::duration{} &&
                 std::abs(host.GetRoot()->GetBounds().width()-m.GetLogicalWidth()) <= 1 &&
                 std::abs(host.GetRoot()->GetBounds().height()-m.GetLogicalHeight()) <= 1;
        if (!waiting || std::abs(m.GetLogicalWidth()-width) > 1 ||
            std::abs(m.GetLogicalHeight()-height) > 1) return;
        waiting = false;
        if (elapsed && elapsed->started_ >= f.draw_started_ && elapsed->ended_ <= f.draw_finished_) {
            layout.Add(elapsed->layout_);
            paint.Add(elapsed->paint_);
        }
        surface.Add(f.surface_ready_-f.draw_started_);
        present.Add(f.submitted_-f.draw_finished_);
        frame.Add(f.submitted_-f.draw_started_);
        request.Add(f.submitted_-begin);
        if (m.refresh_hz_ > 0 && frame.ms.back()*m.refresh_hz_ > 1000) ++slow;
        if (m.refresh_hz_ > 0 && request.ms.back()*m.refresh_hz_ > 1000) ++late;
    });
    auto pump = [&](auto pending) {
        const auto until = Clock::now()+4s;
        while (pending()) {
            if (!valid || Clock::now()>until || !app.Pump(2ms) || window->IsClosed()) return false;
        }
        return valid;
    };
    valid = pump([&] { return count == 0; });
    const auto warmup = Clock::now()+350ms;
    valid &= pump([&] { return Clock::now()<warmup; });
    const auto metrics = window->GetMetrics();
    for (int i=0; i<96 && valid; ++i) {
        const int p = i%48;
        const int step = std::min(p,48-p);
        width = 1392-step*14;
        height = 852-step*8;
        waiting = true;
        begin = Clock::now();
        valid = window->SetClientSize(width,height) && pump([&] { return waiting; });
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    std::printf("Blender %s %.1fHz @%.2fx, over budget (frame %d, request %d) / %zu\n",
                renderer == RenderMode::CPU ? "CPU":"GPU",double(metrics.refresh_hz_),
                double(metrics.scale_),slow,late,frame.ms.size());
    surface.Print("surface");
    layout.Print("layout");
    paint.Print("paint");
    present.Print("submit");
    frame.Print("full frame");
    request.Print("resize to submit");
    return valid && frame.ms.size()==96 && paint.ms.size()==96 ? 0 : 1;
}
}

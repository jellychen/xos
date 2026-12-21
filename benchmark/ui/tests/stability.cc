/**
 * @file stability.cc
 * @brief Exercise the real compositor with bounded measurement storage and no pixel readback.
 */
#include "ui/ui.h"
#include "ui/view/controller/basic/label.h"
#include "ui/view/controller/container/list-view.h"
#include "../process-metrics.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace {
using namespace XOS::UI;
using namespace std::chrono_literals;
using Clock = Window::Clock;

struct Options {
    RenderMode renderer{};
    BackendKind backend = BackendKind::AUTOMATIC;
    WindowBackdrop backdrop = WindowBackdrop::NONE;
    int seconds = 2;
    int growth = 64;
    bool strict = false;
};

bool Parse(int argc, char** argv, Options& options) {
    if (argc < 3 || std::string_view(argv[1]) != "--native") return false;
    const std::string_view mode = argv[2];
    if (mode == "cpu") options.renderer = RenderMode::CPU;
    else if (mode == "gpu") options.renderer = RenderMode::GPU;
    else return false;
    for (int i = 3; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--x11") options.backend = BackendKind::X11;
        else if (arg == "--wayland") options.backend = BackendKind::WAYLAND;
        else if (arg == "--strict") options.strict = true;
        else if (arg == "--backdrop" && i + 1 < argc) {
            const auto role = ParseWindowBackdrop(argv[++i]);
            if (!role) return false;
            options.backdrop = *role;
        } else if ((arg == "--seconds" || arg == "--max-growth-mib") && i + 1 < argc) {
            const std::string_view token(argv[++i]);
            int& value = arg == "--seconds" ? options.seconds : options.growth;
            const auto result = std::from_chars(token.data(), token.data() + token.size(), value);
            if (result.ec != std::errc{} || result.ptr != token.data() + token.size() ||
                value < 1 || value > 31536000) return false;
        } else return false;
    }
    return true;
}

// 0.1 ms buckets, with an explicit overflow bucket and a separate maximum.
struct Durations {
    std::array<std::uint64_t, 1001> counts{};
    std::uint64_t total = 0;
    double peak = 0;
    void Add(Clock::duration elapsed) {
        const double ms = std::chrono::duration<double, std::milli>(elapsed).count();
        ++counts[static_cast<unsigned>(std::clamp(std::ceil(ms * 10), 0., 1000.))];
        ++total;
        peak = std::max(peak, ms);
    }
    double P95() const {
        std::uint64_t sum = 0;
        for (std::size_t i = 0; i < counts.size(); ++i) {
            if ((sum += counts[i]) * 100 >= total * 95) return i * .1;
        }
        return peak;
    }
};

#define EXPECT(test) do { if (!(test)) { std::fprintf(stderr, "FAIL line %d %s\n", \
    __LINE__, #test); return 1; } } while (false)

int Run(const Options& options) {
    auto app = Application::Create(options.backend);
    EXPECT(app && (options.backend == BackendKind::AUTOMATIC || app->GetBackend() == options.backend));
    std::string error;
    const auto row = ParseLayoutXml("<Text font-size='14' text-color='#233654'/>", error);
    EXPECT(row);
    auto list = std::make_shared<ListView>();
    const bool glass = options.backdrop != WindowBackdrop::NONE;
    list->SetBackground(glass ? 0x60f0f5fa : 0xfff0f5fa);
    std::size_t created = 0;
    bool valid = true;
    EXPECT(list->SetRowHeight(24));
    EXPECT(list->SetItems(1000000, [&] {
        ++created;
        auto view = BuildLayout(*row, {}, error);
        valid &= dynamic_cast<Label*>(view.get()) != nullptr;
        return view;
    }, [&](Element& view, std::size_t index) {
        char label[64];
        std::snprintf(label, sizeof(label), "   Record %zu     /     1 000 000", index + 1);
        valid &= view.SetAttribute("text", label);
    }));
    std::uint64_t frames = 0, paced = 0, cycles = 0, longFrames = 0;
    Durations draw, intervals;
    Clock::time_point last{};
    bool measuring = false;
    WindowMetrics submitted{};
    int requestedWidth = 420, requestedHeight = 260;
    double hz = 0;
    const auto host = ElementHost::OpenWindow(*app,
        {.title_ = "UI stability", .width_ = requestedWidth, .height_ = requestedHeight,
         .render_mode_ = options.renderer, .backdrop_ = options.backdrop}, list);
    EXPECT(host);
    const auto window = host->GetWindow();
    const auto materialInstalled = [&] {
        const auto state = window->GetBackdropState();
        return state.requested_ == options.backdrop && state.effective_ == options.backdrop &&
               state.transparent_ == glass && (state.provider_ != WindowBackdropProvider::NONE) == glass;
    };
    if (!materialInstalled()) {
        std::fputs("The requested native window material was not installed. Check compositor support.\n",
                   stderr);
        return 1;
    }
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        const auto& m = frame.metrics_;
        ++frames;
        valid &= materialInstalled();
        valid &= frame.render_mode_ == options.renderer && frame.gpu_readback_ == Clock::duration{};
        submitted = m;
        valid &= m.IsDrawable() && m.MatchesFrame(window->GetMetrics());
        valid &= std::abs(list->GetBounds().width() - m.GetLogicalWidth()) < 1.01f &&
                 std::abs(list->GetBounds().height() - m.GetLogicalHeight()) < 1.01f;
        valid &= list->GetRealizedCount() > 0 &&
                 list->GetRealizedCount() <= std::size_t(std::ceil(m.GetLogicalHeight() / 24)) + 5;
        if (!measuring) return;
        if (m.refresh_hz_ > 0) hz = m.refresh_hz_;
        draw.Add(frame.submitted_ - frame.draw_started_);
        if (frame.display_paced_) {
            ++paced;
            if (last != Clock::time_point{}) {
                const auto delta = frame.submitted_ - last;
                intervals.Add(delta);
                if (hz > 0 && std::chrono::duration<double>(delta).count() * hz > 1.75) ++longFrames;
            }
            last = frame.submitted_;
        }
    });
    const auto pump = [&](Clock::duration time) {
        const auto until = Clock::now() + time;
        while (Clock::now() < until) {
            if (!app->Pump(20ms) || window->IsClosed() || !valid) return false;
        }
        return true;
    };
    const auto settled = [&] {
        const auto m = window->GetMetrics();
        return submitted.MatchesFrame(m) && std::abs(m.GetLogicalWidth() - requestedWidth) <= 1 &&
               std::abs(m.GetLogicalHeight() - requestedHeight) <= 1;
    };
    const auto ready = Clock::now() + 5s;
    while (!frames) EXPECT(Clock::now() < ready && pump(20ms));
    EXPECT(pump(350ms));
    const auto idle = frames;
    const auto cpu = Sample::ProcessSeconds();
    const auto started = Clock::now();
    EXPECT(cpu >= 0 && pump(1s));
    const auto used = Sample::ProcessSeconds() - cpu;
    const auto cpuPercent = used * 100 / std::chrono::duration<double>(Clock::now() - started).count();
    std::printf("Idle submitted %llu frames, CPU %.2f%% of one core\n",
                static_cast<unsigned long long>(frames - idle), cpuPercent);
    EXPECT(frames == idle && used >= 0);
    if (options.strict) EXPECT(cpuPercent <= 5.);

    // Alternate grow/shrink and change a single axis before the scrolling stress run.
    // A window size alone cannot satisfy this test; the submitted buffer has to catch up.
    for (const auto [width, height] : {std::pair{730, 470}, {730, 261}, {421, 261},
                                       {423, 479}, {721, 477}, {420, 260}}) {
        requestedWidth = width;
        requestedHeight = height;
        EXPECT(window->SetClientSize(width, height));
        const auto until = Clock::now() + 2s;
        while (!settled()) EXPECT(Clock::now() < until && pump(5ms));
        EXPECT(valid);
    }
    if (options.strict) {
        // Run on a desktop with a real window manager. Both operations are asynchronous
        // on X11 and Wayland, so require a new matching submission in each direction.
        const auto before = submitted;
        const auto waitForChange = [&](auto predicate) {
            const auto until = Clock::now() + 4s;
            while (!predicate()) {
                if (Clock::now() >= until || !pump(5ms)) return false;
            }
            return valid && submitted.MatchesFrame(window->GetMetrics());
        };
        EXPECT(window->Maximize());
        EXPECT(waitForChange([&] {
            return submitted.GetLogicalWidth() > before.GetLogicalWidth() + 1 &&
                   submitted.GetLogicalHeight() > before.GetLogicalHeight() + 1;
        }));
        EXPECT(window->Restore() && waitForChange(settled));
        std::puts("PASS native maximize/restore with matching submitted viewport");
    }
    list->SetAnimationLoop([&](double time) {
        list->ScrollTo(std::fmod(time * 5800, 23999000.));
    });
    const auto start = Clock::now();
    const auto end = start + std::chrono::seconds(options.seconds);
    auto resize = start + 200ms;
    auto sample = start + std::min(30s, std::chrono::seconds(options.seconds / 4));
    auto lastProgress = start;
    std::uint64_t baseline = 0, peak = 0, count = frames;
    int high = 0;
    measuring = true;
    while (Clock::now() < end) {
        EXPECT(pump(10ms));
        const auto now = Clock::now();
        if (count != frames) {
            count = frames;
            lastProgress = now;
        }
        EXPECT(now - lastProgress < 5s);
        if (now >= resize) {
            const auto phase = static_cast<int>(cycles++ % 32);
            const auto step = std::min(phase, 32 - phase);
            requestedWidth = 420 + 7 * step;
            requestedHeight = 260 + 3 * step;
            EXPECT(window->SetClientSize(requestedWidth, requestedHeight));
            resize = now + 70ms;
            // Repeated template instantiation must not leave a detached subtree alive.
            std::weak_ptr<Element> released;
            {
                auto fresh = BuildLayout(*row, {}, error);
                EXPECT(fresh);
                released = fresh;
            }
            EXPECT(released.expired());
        }
        if (now >= sample) {
            const auto rss = Sample::ReadResidentMemory().current_.value_or(0);
            EXPECT(rss);
            if (!baseline) baseline = rss;
            peak = std::max(peak, rss);
            high = rss > baseline + std::uint64_t(options.growth) * 1048576 ? high + 1 : 0;
            std::printf("t=%.1fs RSS %.2f MiB, peak %.2f MiB, %llu frames, %zu rows\n",
                        std::chrono::duration<double>(now - start).count(), rss / 1048576.,
                        peak / 1048576., static_cast<unsigned long long>(frames), list->GetRealizedCount());
            std::fflush(stdout);
            EXPECT(high < 3);
            sample = now + std::min(60s, std::chrono::seconds(std::max(1, options.seconds / 10)));
        }
    }
    measuring = false;
    list->SetAnimationLoop({});
    EXPECT(pump(300ms) && settled() && valid && cycles > 0 && paced > 1 && baseline);
    const auto stopped = frames;
    EXPECT(pump(350ms) && frames == stopped);
    const auto rss = Sample::ReadResidentMemory().current_.value_or(0);
    EXPECT(rss && rss <= baseline + std::uint64_t(options.growth) * 1048576);
    std::printf("Paced %llu, %.1f Hz, draw + submit p95 %.2f ms, max %.2f ms, "
                "interval p95 %.2f ms, max %.2f ms, %llu resize requests, %zu views, RSS delta %.2f MiB\n",
                static_cast<unsigned long long>(paced), hz, draw.P95(), draw.peak, intervals.P95(),
                intervals.peak, static_cast<unsigned long long>(cycles), created,
                (double(rss) - double(baseline)) / 1048576.);
    std::printf("Intervals longer than 1.75 refresh periods %llu / %llu\n",
                static_cast<unsigned long long>(longFrames), static_cast<unsigned long long>(intervals.total));
    if (options.strict) {
        EXPECT(longFrames <= std::max<std::uint64_t>(1, intervals.total / 100));
        EXPECT(hz > 0 && draw.P95() <= 1000. / hz && intervals.P95() <= 1750. / hz);
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    app->Pump(0ms);
    std::puts("PASS native idle, animation, resize and memory checks");
    return 0;
}
}

int main(int argc, char** argv) {
    Options options;
    if (Parse(argc, argv, options)) return Run(options);
    std::fprintf(stderr, "Usage: ui_stability_tests --native cpu|gpu [--seconds N] "
                         "[--backdrop none|window|sidebar|transient|tabbed] "
                         "[--max-growth-mib N] [--strict] [--x11|--wayland]\n");
    return 2;
}

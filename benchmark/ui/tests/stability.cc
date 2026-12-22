/**
 * @file stability.cc
 * @brief Exercise the real compositor with bounded measurement storage and no pixel readback.
 */
#include "ui/ui.h"
#include "ui/view/controller/basic/label.h"
#include "ui/view/controller/container/list-view.h"
#include "../process-metrics.h"
#include "../frame-interval.h"
#if defined(_WIN32)
#include "../../../components/ui/backend/platform/windows/win32-window.h"
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#if !defined(_WIN32)
#include <dirent.h>
#include <cerrno>
#endif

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
    int targetHz = 0;
    bool strict = false;
    bool interactive = false;
    bool scroll = false;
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
        else if (arg == "--interactive") options.interactive = true;
        else if (arg == "--scroll") options.scroll = true;
        else if (arg == "--strict") options.strict = true;
        else if (arg == "--backdrop" && i + 1 < argc) {
            const auto role = ParseWindowBackdrop(argv[++i]);
            if (!role) return false;
            options.backdrop = *role;
        } else if ((arg == "--seconds" || arg == "--max-growth-mib" || arg == "--target-hz") && i + 1 < argc) {
            const std::string_view token(argv[++i]);
            int& value = arg == "--seconds" ? options.seconds :
                         arg == "--target-hz" ? options.targetHz : options.growth;
            const auto result = std::from_chars(token.data(), token.data() + token.size(), value);
            if (result.ec != std::errc{} || result.ptr != token.data() + token.size() ||
                value < 1 || value > 31536000) return false;
        } else return false;
    }
    if (options.targetHz && (!options.strict || options.targetHz > 1000)) return false;
    return options.interactive ? !options.strict : !options.scroll;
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
            if ((sum += counts[i]) * 100 >= total * 95) return i + 1 == counts.size() ? peak : std::min(peak, i * .1);
        }
        return peak;
    }
};

// Separate geometry submissions from steady animation. Keep fixed-size histograms
// even during multi-day runs, and never write to the console inside a frame callback.
struct SubmissionStats {
    Durations acquire, paint, submit;
    void Add(const FrameSubmission& frame) {
        acquire.Add(frame.surface_ready_ - frame.draw_started_);
        paint.Add(frame.draw_finished_ - frame.surface_ready_);
        submit.Add(frame.submitted_ - frame.draw_finished_);
    }
    void Print(const char* name) const {
        if (!paint.total) return;
        std::printf("%s %llu frames, p95/max ms: acquire %.2f/%.2f, paint %.2f/%.2f, submit %.2f/%.2f\n",
                    name, static_cast<unsigned long long>(paint.total),
                    acquire.P95(), acquire.peak, paint.P95(), paint.peak, submit.P95(), submit.peak);
    }
};

struct IntervalStats {
    SubmissionStats geometry, steady;
    Durations wait, delivery, dispatch, resizeCall, resizeOutsideDraw;
    std::uint64_t sharedTicks = 0;
    Clock::duration resizeDraw{};
    Clock::duration resizeWork{}, worstResize{}, worstInterval{};
    FrameSubmission worst{};
    std::uint64_t longWithResize = 0;
    bool resized = false;
    std::uint64_t overlapped = 0;
    Clock::time_point lastSubmission{};

    void Add(const FrameSubmission& frame, Clock::time_point previous, bool longFrame) {
        if (frame.geometry_changed_) {
            geometry.Add(frame);
            resized = true;
            resizeWork += frame.submitted_ - frame.draw_started_;
            resizeDraw += frame.submitted_ - frame.draw_started_;
            if (frame.display_paced_) ++sharedTicks;
        } else {
            steady.Add(frame);
        }
        const auto prior = lastSubmission;
        lastSubmission = frame.submitted_;
        if (!frame.display_paced_) return;
        if (frame.display_tick_ && frame.display_tick_->requested_ < prior) ++overlapped;
        if (const auto& tick = frame.display_tick_) {
            if (tick->posted_) {
                wait.Add(*tick->posted_ - tick->requested_);
                delivery.Add(tick->received_ - *tick->posted_);
            }
            dispatch.Add(frame.draw_started_ - tick->received_);
        }
        if (longFrame && resized) ++longWithResize;
        if (previous != Clock::time_point{} && frame.submitted_ - previous > worstInterval) {
            worstInterval = frame.submitted_ - previous;
            worstResize = resizeWork;
            worst = frame;
        }
        resized = false;
        resizeWork = {};
    }

    void Print() const {
        std::printf("Display waits armed before previous submit completed %llu\n",
                    static_cast<unsigned long long>(overlapped));
        geometry.Print("Resize");
        steady.Print("Steady");
        if (delivery.total) {
            std::printf("Native wait p95/max %.2f/%.2f ms, worker to UI %.2f/%.2f ms\n",
                        wait.P95(), wait.peak, delivery.P95(), delivery.peak);
        }
        if (dispatch.total) {
            std::printf("UI tick to draw p95/max %.2f/%.2f ms, %llu resize frames shared a display tick\n",
                        dispatch.P95(), dispatch.peak, static_cast<unsigned long long>(sharedTicks));
        }
        if (resizeCall.total) {
            std::printf("SetClientSize p95/max %.2f/%.2f ms, outside resize draw %.2f/%.2f ms\n",
                        resizeCall.P95(), resizeCall.peak, resizeOutsideDraw.P95(), resizeOutsideDraw.peak);
        }
        const auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
        std::printf("Long intervals containing resize %llu, worst interval %.2f ms, "
                    "resize work %.2f ms, final frame acquire/paint/submit %.2f/%.2f/%.2f ms\n",
                    static_cast<unsigned long long>(longWithResize), ms(worstInterval), ms(worstResize),
                    ms(worst.surface_ready_ - worst.draw_started_),
                    ms(worst.draw_finished_ - worst.surface_ready_), ms(worst.submitted_ - worst.draw_finished_));
        if (const auto gap = Sample::FrameInterval::Measure(worst.submitted_ - worstInterval, worst)) {
            std::printf("Worst interval exclusive ms: before request %.2f, tick wait %.2f, delivery %.2f, "
                        "UI to draw %.2f, draw + submit %.2f\n",
                        ms(gap->before_request), ms(gap->wait), gap->delivery ? ms(*gap->delivery) : -1.,
                        ms(gap->dispatch), ms(gap->draw));
        }
        if (const auto& tick = worst.display_tick_) {
            std::printf("Worst interval tick request to UI %.2f ms, UI to draw %.2f ms\n",
                        ms(tick->received_ - tick->requested_), ms(worst.draw_started_ - tick->received_));
        }
    }
};

#define EXPECT(test) do { if (!(test)) { std::fprintf(stderr, "FAIL line %d %s\n", \
    __LINE__, #test); return 1; } } while (false)

/**
 * @brief Count kernel handles or Unix file descriptors, excluding the directory being read.
 * @return Open resource count, or no value if the OS query failed.
 */
std::optional<std::uint64_t> OpenResources() {
#if defined(_WIN32)
    DWORD count = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &count)) return count;
#else
#if defined(__APPLE__)
    DIR* entries = opendir("/dev/fd");
#else
    DIR* entries = opendir("/proc/self/fd");
#endif
    if (entries) {
        std::uint64_t count = 0;
        errno = 0;
        while (const auto* entry = readdir(entries)) {
            if (entry->d_name[0] != '.') ++count;
        }
        const bool ok = !errno && count;
        closedir(entries);
        if (ok) return count - 1;
    }
#endif
    return {};
}

/**
 * @brief Count GUI handles independently of file and kernel handles.
 * @param graphics Select GDI objects instead of USER objects on Windows.
 * @return Current process count, or no value on unsupported platforms or query failure.
 */
std::optional<std::uint64_t> GuiHandles(bool graphics) {
#if defined(_WIN32)
    /*
     * Zero is a valid count when no GUI resources of the requested kind are live.
     */
    SetLastError(ERROR_SUCCESS);
    const auto count =
        GetGuiResources(GetCurrentProcess(), graphics ? GR_GDIOBJECTS : GR_USEROBJECTS);
    if (count || GetLastError() == ERROR_SUCCESS) {
        return count;
    }
#else
    static_cast<void>(graphics);
#endif
    return std::nullopt;
}

/**
 * @brief Track sustained growth and enforce the same limit after animation stops.
 */
struct Growth {
    std::optional<std::uint64_t> baseline;
    unsigned consecutive = 0;

    bool Check(std::optional<std::uint64_t> value, std::uint64_t limit, bool final = false) {
        if (!value) return !baseline;
        if (!baseline) baseline = value;
        consecutive = *value > *baseline + limit ? consecutive + 1 : 0;
        return consecutive < 3 && (!final || !consecutive);
    }
};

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
    Durations draw, intervals, resizeLatency;
    Clock::time_point pendingResize{};
    IntervalStats stages;
    Clock::time_point last{};
    bool measuring = false;
    WindowMetrics submitted{};
    int requestedWidth = 420, requestedHeight = 260;
    double hz = 0;
    const std::string title = std::string("UI stability - ") +
        (options.renderer == RenderMode::GPU ? "GPU" : "CPU") +
        (options.interactive ? (options.scroll ? " manual resize + scrolling" : " manual resize")
                             : " automatic resize stress");
    const auto host = ElementHost::OpenWindow(*app,
        {.title_ = title, .width_ = requestedWidth, .height_ = requestedHeight,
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
        if (pendingResize != Clock::time_point{} &&
            std::abs(m.GetLogicalWidth() - requestedWidth) <= 1 &&
            std::abs(m.GetLogicalHeight() - requestedHeight) <= 1) {
            resizeLatency.Add(frame.submitted_ - pendingResize);
            pendingResize = {};
            ++cycles;
        }
        if (!measuring) return;
        if (options.targetHz && !(std::abs(m.refresh_hz_ - options.targetHz) <= 1.f)) {
            if (valid) std::fprintf(stderr, "Requested %d Hz, detected %.2f Hz\n",
                                    options.targetHz, m.refresh_hz_);
            valid = false;
        }
        if (m.refresh_hz_ > 0) hz = m.refresh_hz_;
        draw.Add(frame.submitted_ - frame.draw_started_);
        valid &= frame.draw_started_ <= frame.surface_ready_ && frame.surface_ready_ <= frame.draw_finished_ &&
                 frame.draw_finished_ <= frame.submitted_;
        const bool longFrame = frame.display_paced_ && last != Clock::time_point{} && hz > 0 &&
            std::chrono::duration<double>(frame.submitted_ - last).count() * hz > 1.75;
        stages.Add(frame, last, longFrame);
        if (frame.display_paced_) {
            ++paced;
            if (last != Clock::time_point{}) {
                const auto delta = frame.submitted_ - last;
                intervals.Add(delta);
                if (longFrame) ++longFrames;
            }
            last = frame.submitted_;
        }
    });
    if (options.interactive) {
        // Never race the user's drag with the scripted SetClientSize/Maximize sequence.
        if (options.scroll) {
            list->SetAnimationLoop([&](double time) {
                list->ScrollTo(std::fmod(time * 84., 23999000.));
            });
        }
        while (!window->IsClosed() && app->Pump(100ms)) {}
        list->SetAnimationLoop({});
        window->SetFrameSubmissionCallback({});
        EXPECT(valid && frames);
        return 0;
    }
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
#if defined(_WIN32)
        EXPECT(settled());
#endif
        const auto until = Clock::now() + 2s;
        while (!settled()) EXPECT(Clock::now() < until && pump(5ms));
        EXPECT(valid);
    }
    list->SetAnimationLoop([&](double time) {
        list->ScrollTo(std::fmod(time * 5800, 23999000.));
    });
    if (options.strict) {
        EXPECT(pump(100ms));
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
#if defined(_WIN32)
        EXPECT(!submitted.MatchesFrame(before) && submitted.MatchesFrame(window->GetMetrics()));
#endif
        EXPECT(waitForChange([&] {
            return submitted.GetLogicalWidth() > before.GetLogicalWidth() + 1 &&
                   submitted.GetLogicalHeight() > before.GetLogicalHeight() + 1;
        }));
        EXPECT(window->Restore());
#if defined(_WIN32)
        EXPECT(settled());
#endif
        EXPECT(waitForChange(settled));
        std::puts("PASS native maximize/restore with matching submitted viewport");
    }
    const auto start = Clock::now();
    const auto end = start + std::chrono::seconds(options.seconds);
    auto resize = start + 200ms;
    auto sample = start + std::min(30000ms, std::chrono::milliseconds(options.seconds * 250LL));
    auto lastProgress = start;
    std::uint64_t count = paced;
    const auto limit = std::uint64_t(options.growth) * 1048576;
    /*
     * GPU cache counters exclude driver allocations. Sample the process on the
     * actual presentation adapter alongside the OS and Skia counters.
     */
    const auto localVideoMemory = [&]() -> std::optional<std::uint64_t> {
#if defined(_WIN32)
        return static_cast<const Detail::Win32Window&>(*window).GetLocalVideoMemoryBytes();
#else
        return std::nullopt;
#endif
    };
    /*
     * GUI handles and process kernel handles have independent lifetimes and quotas.
     */
    Growth resident, charged, resources, video, graphics, user;
    const auto metric = [](const auto& value) {
        return value ? static_cast<long long>(*value) : -1LL;
    };
    // Instrument just the draw preceding each sample, keeping normal frames uninstrumented.
    bool collecting = false;
    measuring = true;
    while (Clock::now() < end) {
        if (!collecting && Clock::now() + 50ms >= sample) {
            host->SetDrawTimingEnabled(true);
            collecting = true;
        }
        EXPECT(pump(10ms));
        const auto now = Clock::now();
        // A synchronous resize submission must never mask a stopped display clock.
        EXPECT(now - lastProgress < 5s);
        if (count != paced) {
            count = paced;
            lastProgress = now;
        }
        // Do not let unrelated animation frames hide an unacknowledged resize.
        if (pendingResize != Clock::time_point{}) {
            EXPECT(now - pendingResize < 2s);
        } else if (now >= resize) {
            const auto phase = static_cast<int>((cycles + 1) % 32);
            const auto step = std::min(phase, 32 - phase);
            requestedWidth = 420 + 7 * step;
            requestedHeight = 260 + 3 * step;
            stages.resizeDraw = {};
            const auto resizeStart = Clock::now();
            pendingResize = resizeStart;
            EXPECT(window->SetClientSize(requestedWidth, requestedHeight));
            const auto spent = Clock::now() - resizeStart;
            stages.resizeCall.Add(spent);
            stages.resizeOutsideDraw.Add(spent - stages.resizeDraw);
#if defined(_WIN32)
            EXPECT(settled() && pendingResize == Clock::time_point{});
#endif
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
        if (now >= sample && host->GetLastDrawTiming()) {
            const auto& drawSample = *host->GetLastDrawTiming();
            const auto memory = Sample::ReadResidentMemory();
            const auto charge = memory.private_commit_ ? memory.private_commit_ : memory.footprint_;
            const auto handles = OpenResources();
            const auto localBytes = localVideoMemory();
            const auto gdiCount = GuiHandles(true);
            const auto userCount = GuiHandles(false);
            std::printf("SOAK {\"elapsed_ms\":%lld,\"rss_bytes\":%lld,\"peak_rss_bytes\":%lld,"
                        "\"private_commit_bytes\":%lld,\"footprint_bytes\":%lld,\"open_resources\":%lld,"
                        "\"gpu_local_bytes\":%lld,\"gdi_objects\":%lld,\"user_objects\":%lld,"
                        "\"gpu_cache_bytes\":%lld,\"tile_bytes\":%llu,\"paced\":%llu,\"resizes\":%llu,"
                        "\"resize_max_us\":%lld,\"long_intervals\":%llu,\"rows\":%zu}\n",
                        static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count()),
                        metric(memory.current_), metric(memory.peak_), metric(memory.private_commit_),
                        metric(memory.footprint_), metric(handles), metric(localBytes),
                        metric(gdiCount), metric(userCount), metric(drawSample.gpu_cache_bytes_),
                        static_cast<unsigned long long>(drawSample.tile_backing_bytes_),
                        static_cast<unsigned long long>(paced), static_cast<unsigned long long>(cycles),
                        static_cast<long long>(resizeLatency.peak * 1000),
                        static_cast<unsigned long long>(longFrames), list->GetRealizedCount());
            std::fflush(stdout);
            host->SetDrawTimingEnabled(false);
            collecting = false;
            EXPECT(memory.current_.value_or(0) && resident.Check(memory.current_, limit));
            EXPECT(charged.Check(charge, limit));
            EXPECT(handles && resources.Check(handles, 64));
            EXPECT(video.Check(localBytes, limit));
            EXPECT(graphics.Check(gdiCount, 64));
            EXPECT(user.Check(userCount, 64));
            sample = now + std::min(60s, std::chrono::seconds(std::max(1, options.seconds / 10)));
        }
    }
    const auto elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    const double pacedRate = paced / elapsed;
    std::printf("Display-paced submissions %.2f/s over %.3f s, target %d Hz\n",
                pacedRate, elapsed, options.targetHz);
    measuring = false;
    host->SetDrawTimingEnabled(false);
    list->SetAnimationLoop({});
    EXPECT(pump(300ms) && settled() && valid && cycles > 0 && paced > 1 && resident.baseline);
    EXPECT(pendingResize == Clock::time_point{} && resizeLatency.peak < 2000.);
    const auto stopped = frames;
    EXPECT(pump(350ms) && frames == stopped);
    const auto memory = Sample::ReadResidentMemory();
    const auto rss = memory.current_.value_or(0);
    EXPECT(rss && resident.Check(memory.current_, limit, true));
    EXPECT(charged.Check(memory.private_commit_ ? memory.private_commit_ : memory.footprint_, limit, true));

    /*
     * The final sample follows an idle period with no new rendering work.
     */
    const auto finalVideo = localVideoMemory();
    const auto finalHandles = OpenResources();
    const auto finalGdi = GuiHandles(true);
    const auto finalUser = GuiHandles(false);
    std::printf("Idle resources: handles %lld, GDI %lld, USER %lld, local GPU bytes %lld\n",
                metric(finalHandles), metric(finalGdi), metric(finalUser), metric(finalVideo));
    EXPECT(finalHandles && resources.Check(finalHandles, 64, true));
    EXPECT(video.Check(finalVideo, limit, true));
    EXPECT(graphics.Check(finalGdi, 64, true));
    EXPECT(user.Check(finalUser, 64, true));
    std::printf("Paced %llu, %.1f Hz, draw + submit p95 %.2f ms, max %.2f ms, "
                "interval p95 %.2f ms, max %.2f ms, %llu confirmed resizes, %zu views, RSS delta %.2f MiB\n",
                static_cast<unsigned long long>(paced), hz, draw.P95(), draw.peak, intervals.P95(),
                intervals.peak, static_cast<unsigned long long>(cycles), created,
                (double(rss) - double(*resident.baseline)) / 1048576.);
    std::printf("Intervals longer than 1.75 refresh periods %llu / %llu\n",
                static_cast<unsigned long long>(longFrames), static_cast<unsigned long long>(intervals.total));
    std::printf("Resize to matching submission p95 %.2f ms, max %.2f ms\n",
                resizeLatency.P95(), resizeLatency.peak);
    stages.Print();
    if (options.strict) {
        // A short count of dropped frames must not mask a multi-second stall.
        // Allow six refresh periods on lower-rate displays and 100 ms at 60 Hz+.
        EXPECT(hz > 0);
#if defined(_WIN32)
        // The animation loop always requests another tick. Verify that the DXGI
        // wait actually overlaps submission, even if the driver happens to be fast.
        EXPECT(stages.overlapped > 0);
#endif
        if (options.targetHz) EXPECT(pacedRate >= options.targetHz * .95);
        const double stallLimit = std::max(100., 6000. / hz);
        EXPECT(intervals.peak <= stallLimit && draw.peak <= stallLimit);
        EXPECT(longFrames <= std::max<std::uint64_t>(1, intervals.total / 100));
        EXPECT(draw.P95() <= 1000. / hz && intervals.P95() <= 1750. / hz);
    }
    window->SetFrameSubmissionCallback({});
    window->Close();
    app->Pump(0ms);
    std::printf("SOAK_END {\"elapsed_ms\":%lld,\"paced\":%llu,\"resizes\":%llu,"
                "\"resize_max_us\":%lld,\"long_intervals\":%llu,\"gpu_local_bytes\":%lld,"
                "\"open_resources\":%lld,\"gdi_objects\":%lld,\"user_objects\":%lld}\n",
                static_cast<long long>(elapsed * 1000), static_cast<unsigned long long>(paced),
                static_cast<unsigned long long>(cycles), static_cast<long long>(resizeLatency.peak * 1000),
                static_cast<unsigned long long>(longFrames),
                metric(finalVideo), metric(finalHandles), metric(finalGdi), metric(finalUser));
    std::puts("PASS native idle, animation, resize and memory checks");
    return 0;
}
}

int main(int argc, char** argv) {
    Options options;
    if (Parse(argc, argv, options)) return Run(options);
    std::fprintf(stderr, "Usage: ui_stability_tests --native cpu|gpu [--seconds N] "
                         "[--backdrop none|window|sidebar|transient|tabbed] "
                         "[--max-growth-mib N] [--strict [--target-hz N] | --interactive [--scroll]] [--x11|--wayland]\n");
    return 2;
}

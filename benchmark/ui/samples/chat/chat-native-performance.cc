/**
 * @file chat-native-performance.cc
 * @brief Measures the native window's response to a repeatable chat workload.
 */

#include "chat-demo.h"
#include "chat-keyboard-probe.h"
#include "message-row.h"

#include "ui/platform/application.h"
#include "ui/platform/pointer-event.h"
#include "ui/platform/text-input-event.h"
#include "../../../../common/functional/scope-exit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iomanip>
#include <numeric>
#include <ostream>
#include <span>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include "ui/platform/unicode.h"
#elif defined(__APPLE__)
#include <mach/mach.h>
#else
#include <cstdio>
#include <sys/resource.h>
#include <unistd.h>
#endif
#if defined(__linux__)
#include "ui/platform/backend/linux/x11/x11-window.h"
#endif

namespace XOS::UI::Sample {

#if defined(__APPLE__)
/**
 * @brief Apply a client size without a maximize animation.
 * @param title UTF-8 title of the chat window in this process.
 * @param width Requested client width in points.
 * @param height Requested client height in points.
 * @return True when the window was found and AppKit accepted the size.
 */
bool ResizeAppKitChatWindow(std::string_view title, int width, int height);

/**
 * @brief Observe native keyboard focus before measuring AppKit input.
 * @param title Title of the window under test.
 * @param ready Callback invoked once when the window receives native keyboard focus.
 * @return Cancellation callback, or empty when the window cannot be observed.
 */
std::function<void()> AwaitAppKitChatKeyboard(std::string_view title, std::function<void()> ready);

/**
 * @brief Report the AppKit desktop state used to diagnose failed focus acquisition.
 * @param title Title of the window under test.
 * @return Foreground application and benchmark key-window status.
 */
std::string GetAppKitChatKeyboardFocusDetails(std::string_view title);

/**
 * @brief Filter unrelated keys targeting the AppKit benchmark window.
 * @param title Title of the window under test.
 * @return Callback that removes the local filter, or empty on setup failure.
 */
std::function<void()> MonitorAppKitChatKeyboard(std::string_view title);

/**
 * @brief Queue one keyboard event in the AppKit application event queue.
 * @param title Title of the benchmark window.
 * @param insertion True for an insertion, false for Backspace.
 * @return True when the event was queued.
 */
bool QueueAppKitChatKey(std::string_view title, bool insertion);
#endif

namespace {

/**
 * @brief Ordered native interactions in the benchmark.
 */
enum class Phase {
    /**
     * @brief Wait for a drawable and its initial layout.
     */
    FIRST_FRAME,
    /**
     * @brief Scroll both virtual lists through real hit testing and view events.
     */
    SCROLL,
    /**
     * @brief Send confirmed text and deletion commands to the focused editor.
     */
    EDIT,
    /**
     * @brief Sample keyboard edits while both lists scroll and history rows update.
     */
    EDIT_AND_SCROLL,
    /**
     * @brief Track individual client-size changes while the lists are visible.
     */
    RESIZE,
    /**
     * @brief Wait for a frame using the maximized geometry.
     */
    MAXIMIZE,
    /**
     * @brief Wait for a frame using the restored geometry.
     */
    RESTORE,
    /**
     * @brief Confirm that the newest appended message can be realized after the timed workload.
     */
    ROLLING_TAIL,
    /**
     * @brief Wait for native commits to settle before reading retained memory.
     */
    SETTLE,
    /**
     * @brief All interactions have been validated.
     */
    COMPLETE,
};

/**
 * @brief Return the name of the phase used in timeout diagnostics.
 * @param phase Current interaction being measured.
 * @return Stable diagnostic name.
 */
std::string_view GetPhaseName(Phase phase) noexcept {
    switch (phase) {
    case Phase::FIRST_FRAME:     return "first frame";
    case Phase::SCROLL:          return "scroll";
    case Phase::EDIT:            return "edit";
    case Phase::EDIT_AND_SCROLL: return "edit during scrolling and row updates";
    case Phase::RESIZE:          return "continuous resize";
    case Phase::MAXIMIZE:        return "maximize";
    case Phase::RESTORE:         return "restore";
    case Phase::ROLLING_TAIL:    return "rolling history tail";
    case Phase::SETTLE:         return "post-restore display ticks";
    case Phase::COMPLETE:        return "complete";
    }
    return "unknown";
}

#if defined(_WIN32)
/**
 * @brief Find the benchmark HWND while verifying it belongs to this process.
 * @param title Title of the benchmark window.
 * @return Matching HWND, or null if it is unavailable.
 */
HWND FindWin32ChatWindow(std::string_view title) {
    const auto         text = Detail::ToUtf16(title);
    const std::wstring nativeTitle(text.begin(), text.end());
    const auto         window  = FindWindowW(nullptr, nativeTitle.c_str());
    DWORD              process = 0;
    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId()
               ? window
               : nullptr;
}

/**
 * @brief Resize the client area while preserving the current native frame and monitor.
 * @param window Benchmark window in this process.
 * @param physical Requested client size in physical pixels.
 * @return True when the Win32 window manager accepted the request.
 */
bool ResizeWin32ChatWindow(HWND window, SkISize physical) {
    RECT frame{};
    RECT client{};
    if (!GetWindowRect(window, &frame) || !GetClientRect(window, &client)) {
        return false;
    }
    return SetWindowPos(
               window,
               nullptr,
               0,
               0,
               frame.right - frame.left + physical.width() - (client.right - client.left),
               frame.bottom - frame.top + physical.height() - (client.bottom - client.top),
               SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}
#endif

/**
 * @brief Queue a native message or request a key from the isolated desktop test driver.
 * @param title Title of the sample window owned by this process.
 * @param insertion True to insert a, false to delete it.
 * @param output Benchmark diagnostics or the Linux driver handshake.
 * @return True when the native key or driver request has been queued.
 */
bool QueueChatKey(std::string_view title, bool insertion, std::ostream& output) {
#if defined(__APPLE__)
    if (!QueueAppKitChatKey(title, insertion)) {
        output << GetAppKitChatKeyboardFocusDetails(title) << '\n';
        return false;
    }
    return true;
#elif defined(_WIN32)
    static_cast<void>(output);
    const auto window = FindWin32ChatWindow(title);
    if (!window) {
        return false;
    }
    return insertion ? PostMessageW(window, WM_CHAR, L'a', 1) != 0
                     : PostMessageW(window, WM_KEYDOWN, VK_BACK, 1) != 0;
#else
    static_cast<void>(title);
    output << "chat-keyboard: " << (insertion ? "a" : "BackSpace") << std::endl;
    return static_cast<bool>(output);
#endif
}

/**
 * @brief Label the concrete backend used to produce the samples.
 * @param backend Active platform API.
 * @return Stable backend name for comparison across runs.
 */
std::string_view GetBackendName(BackendKind backend) noexcept {
    switch (backend) {
    case BackendKind::APPKIT:    return "AppKit";
    case BackendKind::WINDOWS:   return "Win32";
    case BackendKind::X11:       return "X11";
    case BackendKind::WAYLAND:   return "Wayland";
    case BackendKind::AUTOMATIC: break;
    }
    return "unknown";
}

/**
 * @brief Process memory readings at one benchmark milestone.
 */
struct ResidentMemory {
    /**
     * @brief Current resident bytes, or working set on Win32.
     */
    std::optional<std::uint64_t> current_{};

    /**
     * @brief Highest resident byte count since launch, or peak working set on Win32.
     */
    std::optional<std::uint64_t> peak_{};

    /**
     * @brief Byte count charged to the process by the macOS memory ledger, if available.
     */
    std::optional<std::uint64_t> footprint_{};
};

/**
 * @brief Read native process counters outside timed scrolling and input samples.
 * @return Available current and peak counters in bytes.
 */
ResidentMemory ReadResidentMemory() noexcept {
    ResidentMemory result;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS memory{};
    memory.cb = sizeof(memory);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) {
        result.current_ = memory.WorkingSetSize;
        result.peak_    = memory.PeakWorkingSetSize;
    }
#elif defined(__APPLE__)
    task_vm_info_data_t    memory{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&memory), &count) ==
            KERN_SUCCESS &&
        count >= TASK_VM_INFO_REV0_COUNT) {
        result.current_ = memory.resident_size;
        result.peak_    = memory.resident_size_peak;
        if (count >= TASK_VM_INFO_REV1_COUNT) {
            result.footprint_ = memory.phys_footprint;
        }
    }
#else
    rusage memory{};
    if (getrusage(RUSAGE_SELF, &memory) == 0 && memory.ru_maxrss >= 0) {
        result.peak_ = static_cast<std::uint64_t>(memory.ru_maxrss) * 1024;
    }
#if defined(__linux__)
    if (auto* statm = std::fopen("/proc/self/statm", "r")) {
        const auto         pageSize = sysconf(_SC_PAGESIZE);
        unsigned long long pages{};
        if (pageSize > 0 && std::fscanf(statm, "%*s %llu", &pages) == 1) {
            result.current_ = static_cast<std::uint64_t>(pages) * pageSize;
        }
        std::fclose(statm);
    }
#endif
#endif
    return result;
}

/**
 * @brief Print available readings of one counter across the benchmark milestones.
 * @param output Destination for the diagnostics.
 * @param label Display name of the counter.
 * @param milestones Named samples in chronological order.
 * @param counter Which counter to report from every sample.
 */
void ReportResidentMemory(
    std::ostream&                                                output,
    std::string_view                                             label,
    std::span<const std::pair<std::string_view, ResidentMemory>> milestones,
    std::optional<std::uint64_t> ResidentMemory::* counter) {
    constexpr double kMiB   = 1024.0 * 1024.0;
    auto             prefix = label;
    for (const auto& [stage, memory] : milestones) {
        if (const auto value = memory.*counter) {
            output << prefix << stage << ' ' << *value / kMiB;
            prefix = ", ";
        }
    }
    if (prefix != label) {
        output << '\n';
    }
}

/**
 * @brief Compare successive native presentation timestamps within a benchmark phase.
 * @param previous Earlier submitted frame's display tick.
 * @param current Current submitted frame's display tick.
 * @return Time between native targets in milliseconds, when available and increasing.
 */
std::optional<double> GetNativeTickInterval(
    const std::optional<DisplayTick>& previous,
    const std::optional<DisplayTick>& current) {
    if (!previous || !current || !previous->native_time_us_ || !current->native_time_us_ ||
        *previous->native_time_us_ >= *current->native_time_us_) {
        return {};
    }
    return (*current->native_time_us_ - *previous->native_time_us_) / 1000.0;
}

/**
 * @brief Find the center of a list viewport through untransformed XML containers.
 * @param element Current element in the chat tree.
 * @param target List receiving the wheel event.
 * @param offset Accumulated ancestor position in logical window pixels.
 * @return Element center, if the target is present and has positive size.
 */
std::optional<SkPoint>
FindViewportCenter(const Element& element, const Element& target, SkPoint offset = {}) {
    const auto bounds = element.GetBounds();
    if (&element == &target) {
        return bounds.isEmpty()
                   ? std::nullopt
                   : std::optional(SkPoint::Make(
                         offset.x() + bounds.centerX(), offset.y() + bounds.centerY()));
    }
    if (const auto* group = dynamic_cast<const ElementGroup*>(&element)) {
        offset.offset(bounds.x(), bounds.y());
        for (const auto& child : group->GetChildren()) {
            if (const auto point = FindViewportCenter(*child, target, offset)) {
                return point;
            }
        }
    }
    return std::nullopt;
}

/**
 * @brief Check whether a native frame used the indicated physical geometry.
 * @param actual Metrics of a submitted frame.
 * @param expected Metrics to compare against.
 * @return True when the dimensions and pixel scale match.
 */
bool SameGeometry(const WindowMetrics& actual, const WindowMetrics& expected) noexcept {
    return actual.pixel_width_ == expected.pixel_width_ &&
           actual.pixel_height_ == expected.pixel_height_ && actual.scale_ == expected.scale_;
}

/**
 * @brief Convert a clock interval to fractional milliseconds.
 * @param elapsed Measured duration.
 * @return Millisecond value for reports.
 */
double Millis(Window::Clock::duration elapsed) noexcept {
    return std::chrono::duration<double, std::milli>(elapsed).count();
}

/**
 * @brief Report the distribution of one fully sampled interaction.
 * @param output Stream receiving names and sample statistics.
 * @param label Measurement name.
 * @param times Nonempty millisecond samples, sorted in place.
 * @param budget Display interval reference in milliseconds.
 * @return The 95th percentile in milliseconds.
 */
double ReportSamples(
    std::ostream&     output,
    std::string_view  label,
    std::span<double> times,
    double            budget) {
    std::ranges::sort(times);
    const auto late = std::upper_bound(times.begin(), times.end(), budget);
    const auto p95  = times[(times.size() * 95 + 99) / 100 - 1];
    output << label << " (" << times.size() << ", ms)  p50 " << times[times.size() / 2] << "  p95 "
           << p95 << "  max " << times.back() << "  over " << budget << " ms "
           << (times.end() - late) << '\n';
    return p95;
}

/**
 * @brief Report time spent editing, waiting for a draw and submitting the first edited frame.
 * @param output Stream receiving names and sample statistics.
 * @param workload Label distinguishing an idle editor from concurrent list work.
 * @param samples Complete, paired keyboard measurements.
 * @param period Nominal output interval in milliseconds.
 * @return Dispatch-to-submission p95 in milliseconds.
 */
double ReportKeyboardSamples(
    std::ostream&                   output,
    std::string_view                workload,
    std::span<const KeyboardSample> samples,
    double                          period) {
    constexpr std::pair<std::string_view, Window::Clock::duration KeyboardSample::*> kPhases[]{
        {  "dispatch to edit",     &KeyboardSample::edit_work_},
        {      "edit to draw", &KeyboardSample::wait_for_draw_},
        {    "draw to submit",    &KeyboardSample::frame_work_},
        {"dispatch to submit",    &KeyboardSample::submission_},
    };
    std::vector<double> times(samples.size());
    const std::string   prefix = std::string(workload) + " keyboard ";
    double              p95    = 0;
    for (const auto& [name, duration] : kPhases) {
        std::ranges::transform(samples, times.begin(), [&](const KeyboardSample& sample) {
            return Millis(sample.*duration);
        });
        p95 = ReportSamples(output, prefix + std::string(name), times, period);
    }
    return p95;
}

/**
 * @brief Report throughput and gaps against the nominal output period.
 * @param output Stream receiving the rate and interval statistics.
 * @param label Measured scrolling workload.
 * @param intervals Nonempty millisecond intervals, sorted in place for percentile reporting.
 * @param period Nominal duration of one output refresh in milliseconds.
 * @param verifyPerformance True to check the rate against the display and bound slow frames.
 * @return True when reporting only or all cadence limits are met.
 */
bool ReportCadence(
    std::ostream&     output,
    std::string_view  label,
    std::span<double> intervals,
    double            period,
    bool              verifyPerformance) {
    const auto elapsed = std::accumulate(intervals.begin(), intervals.end(), 0.0);
    const auto rate    = elapsed > 0 ? intervals.size() * 1000.0 / elapsed : 0;
    output << label << " rate: " << rate << " submits/s\n";
    const auto p95 = ReportSamples(output, label, intervals, period * 1.5);
    if (!verifyPerformance) {
        return true;
    }
    const auto refreshRate = 1000.0 / period;
    const bool rateMatches = rate >= .95 * refreshRate && rate <= 1.05 * refreshRate;
    if (!rateMatches) {
        output << "Performance budget exceeded for " << label << " (rate " << rate
               << " submits/s outside 95%-105% of " << refreshRate << " Hz).\n";
    }
    const bool gapsFit = p95 <= 1.5 * period && intervals.back() <= 3 * period;
    if (!gapsFit) {
        output << "Performance budget exceeded for " << label
               << " (p95 above 1.5 periods or max above 3 periods).\n";
    }
    return rateMatches && gapsFit;
}

}

/**
 * @brief Measure continuous native submissions while interacting with the real chat window.
 * @param app Application owning the native desktop loop.
 * @param window Live chat window.
 * @param host Attached host for the XML view tree.
 * @param output Diagnostic stream for measurements and functional failures.
 * @param itemCount Number of logical entries in each list, at least 50,000.
 * @param nativeKeyboard True to measure desktop keyboard input at idle and under concurrent load.
 * @param renderMode Required renderer selected at startup.
 * @param verifyPerformance Enforce timing and resource limits as well as correctness.
 * @param rolling True to update the history with a bounded stream of new messages.
 * @return True when the requested workload meets the functional and enabled performance checks.
 */
bool ChatDemo::CheckNativePerformance(
    Application&  app,
    Window&       window,
    ElementHost&  host,
    std::ostream& output,
    std::size_t   itemCount,
    bool          nativeKeyboard,
    RenderMode    renderMode,
    bool          verifyPerformance,
    bool          rolling) {
    using Clock = Window::Clock;
    using namespace std::chrono_literals;
    constexpr std::size_t kRollingTailRoom  = 6000;
    constexpr std::size_t kWarmupFrames     = 12;
    constexpr std::size_t kScrollSamples    = 180;
    constexpr std::size_t kPlainSamples     = kScrollSamples / 2;
    constexpr std::size_t kUpdatedRows      = 512;
    constexpr std::size_t kRollingRows      = 192;
    constexpr std::size_t kLargeRollingRows = 640;
    constexpr std::size_t kEditSamples      = 32;
    constexpr std::size_t kMixedKeySpacing  = 3;
    constexpr float       kRowHeight        = 65;
    constexpr std::size_t kVisibleAllowance = 6;
    // The extended scenario retires more than half the model, including an index rebase.
    const auto rollingRows = itemCount >= 200000 ? kLargeRollingRows : kRollingRows;

    const auto title = GetTitle();
#if defined(__APPLE__)
    const auto removeMonitor =
        nativeKeyboard ? MonitorAppKitChatKeyboard(title) : std::function<void()>{};
    if (nativeKeyboard && !removeMonitor) {
        output << "Native keyboard benchmark could not monitor the AppKit key queue.\n";
        return false;
    }
    const XOS::Common::ScopeExit stopMonitoring([&]() noexcept {
        if (removeMonitor) {
            removeMonitor();
        }
    });
#endif
    const auto memoryBefore = ReadResidentMemory();
    const auto loadStart         = Clock::now();
    const auto historyHead       = rolling ? std::make_shared<std::size_t>(0) : nullptr;
    PopulateStressData(itemCount, historyHead);
    const auto dataReady       = Clock::now();
    const auto memoryWithModel = ReadResidentMemory();
    // Start after the records the batch phases will retire, leaving room to scroll forward.
    history_->ScrollToIndex(rolling ? itemCount - kRollingTailRoom : 0);
    if (conversations_.size() != itemCount || filtered_.size() != itemCount ||
        conversations_[selected_].messages_.size() != itemCount || !composer_->SetText("")) {
        output << "Native benchmark could not initialize the requested model.\n";
        return false;
    }

    // Retain attachment space while alternating between two synthetic row geometries.
    std::array<float, kUpdatedRows> compactHeights{};
    std::array<float, kUpdatedRows> expandedHeights{};
    auto&                           messages = conversations_[selected_].messages_;
    for (std::size_t index = 0; index < kUpdatedRows; ++index) {
        compactHeights[index]  = messages[index].photo_.empty() ? 65.f : 195.f;
        expandedHeights[index] = compactHeights[index] + 12;
    }

    std::array<double, kScrollSamples>       scrollIntervals{};
    std::array<double, kScrollSamples>       scrollLatency{};
    std::array<double, kScrollSamples>       scrollAcquire{};
    std::array<double, kScrollSamples>       scrollDraw{};
    std::array<double, kScrollSamples>       scrollSubmit{};
    std::array<double, kScrollSamples>       scrollReadback{};
    std::array<double, kScrollSamples>       scrollHandoff{};
    std::array<double, kScrollSamples>       scrollWork{};
    std::array<double, kPlainSamples>        batchHeights{};
    std::array<double, kPlainSamples>        batchRefresh{};
    constexpr std::array<std::string_view, 8> kDrawStages{
        "surface acquisition", "surface clear and host entry", "layout and row realization",
        "animation and frame update", "native child synchronization", "Skia scene paint",
        "post-paint and host exit", "native submission"};
    using FrameStageSamples = std::array<std::vector<double>, kDrawStages.size()>;
    FrameStageSamples plainStages, batchStages, idleStages, mixedStages, resizeStages;
    for (auto* samples : {&plainStages, &batchStages, &idleStages, &mixedStages, &resizeStages}) {
        for (auto& values : *samples) {
            values.reserve(kScrollSamples);
        }
    }
    std::array<double, kScrollSamples>       scrollTickWait{};
    std::array<double, kScrollSamples>       scrollTickDispatch{};
    std::array<double, kScrollSamples>       scrollNativeIntervals{};
    std::array<double, kEditSamples>         editLatency{};
    std::array<KeyboardSample, kEditSamples> idleKeyboard{};
    std::array<KeyboardSample, kEditSamples> mixedKeyboard{};
    std::optional<ChatKeyboardProbe>         keyboard;
    if (nativeKeyboard) {
        keyboard.emplace(*composer_);
    }
    std::vector<double> mixedIntervals;
    std::vector<double> mixedNativeIntervals;
    std::vector<double> mixedWork;
    mixedIntervals.reserve(kEditSamples * (kMixedKeySpacing + 1));
    mixedNativeIntervals.reserve(mixedIntervals.capacity());
    mixedWork.reserve(mixedIntervals.capacity());
    std::optional<FrameSubmission> slowestMixedFrame;
    std::optional<double>          slowestMixedNativeInterval;
    double                         longestMixedInterval = 0;
    double                         slowestMixedListWork = 0;
    std::optional<DisplayTick>     previousScrollTick;
    std::optional<DisplayTick>     previousMixedTick;
    std::size_t                    observedScrollTicks  = 0;
    std::size_t                    nativeIntervals      = 0;
    std::size_t                    counterIntervals     = 0;
    std::size_t                    multiPeriodIntervals = 0;
    std::size_t                    scrollStep           = 0;
    std::size_t                    editStep             = 0;
    std::size_t                    pacedScroll          = 0;
    std::size_t                    peakList             = 0;
    std::size_t                    peakHistory          = 0;
    WindowMetrics                  initialMetrics;
    WindowMetrics                  maximizedMetrics;
    SkPoint                        listPoint{};
    SkPoint                        historyPoint{};
    Clock::time_point              previousSubmission;
    Clock::time_point              requestStarted;
    Clock::time_point              scrollWorkFinished;
    double                         firstFrame = 0;
    double                         maximizeMs = 0;
    double                         restoreMs  = 0;
    ResidentMemory                 memoryBeforeResize;
    ResidentMemory                 memoryAfterContinuousResize;
    ResidentMemory                 memoryAfterMaximize;
    ResidentMemory                 memoryAfterRestore;
    ResidentMemory                 memorySettled;
    // The native window can move between these sizes without crossing its minimum bounds.
    constexpr std::size_t              kResizeStepsPerDirection = 40;
    constexpr auto                     kResizeSamples           = 2 * kResizeStepsPerDirection;
    std::array<double, kResizeSamples> resizeLatency{};
    std::array<double, kResizeSamples> resizeAcquire{};
    std::array<double, kResizeSamples> resizeDraw{};
    std::array<double, kResizeSamples> resizeSubmit{};
    std::array<double, kResizeSamples> resizeAfterConfigure{};
    std::optional<SkISize>             requestedSize;
    std::size_t                        resizeStep               = 0;
    std::size_t                        pacedResize              = 0;
    std::size_t                        intermediateResizeFrames = 0;
    std::size_t                        observedResizeConfigs    = 0;

    // Native test drivers send a size request in their platform's coordinate space.
    std::function<bool(SkISize, SkISize)> resizeClient;
#if defined(__APPLE__)
    resizeClient = [&](SkISize logical, SkISize) {
        return ResizeAppKitChatWindow(title, logical.width(), logical.height());
    };
#elif defined(_WIN32)
    const auto handle = FindWin32ChatWindow(title);
    if (!handle) {
        output << "Native benchmark could not locate its Win32 window for resizing.\n";
        return false;
    }
    resizeClient = [handle](SkISize, SkISize physical) {
        return ResizeWin32ChatWindow(handle, physical);
    };
#elif defined(__linux__)
    const auto* x11 = dynamic_cast<Detail::X11Window*>(&window);
    const std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> resizeConnection(
        x11 ? xcb_connect(nullptr, nullptr) : nullptr, xcb_disconnect);
    if (x11) {
        if (!resizeConnection || xcb_connection_has_error(resizeConnection.get()) || !x11->xid_) {
            output << "Native benchmark could not connect an independent X11 resize client.\n";
            return false;
        }
        resizeClient = [&](SkISize, SkISize physical) {
            const std::uint32_t dimensions[]{
                static_cast<std::uint32_t>(physical.width()),
                static_cast<std::uint32_t>(physical.height())};
            auto* connection = resizeConnection.get();
            xcb_configure_window(
                connection,
                x11->xid_,
                XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
                dimensions);
            return xcb_flush(connection) > 0;
        };
    }
#endif
    auto phase  = Phase::FIRST_FRAME;
    bool failed = false;

    const auto fail = [&](std::string_view reason) {
        output << "Native benchmark failed during " << GetPhaseName(phase) << " — " << reason
               << '\n';
        failed = true;
        app.Quit();
    };
    const auto getAnchor = [&]() -> std::shared_ptr<MessageRow> {
        const auto hit      = host.PickElement(historyPoint);
        const auto contains = [&](const auto& visit, const Element& candidate) -> bool {
            if (&candidate == hit.get()) {
                return true;
            }
            const auto* group = dynamic_cast<const ElementGroup*>(&candidate);
            return group && std::ranges::any_of(group->GetChildren(), [&](const auto& child) {
                       return visit(visit, *child);
                   });
        };
        const auto children = history_->GetChildren();
        const auto found    = std::ranges::find_if(
            children, [&](const auto& child) { return contains(contains, *child); });
        return found == children.end() ? nullptr : std::dynamic_pointer_cast<MessageRow>(*found);
    };
    const auto scroll = [&] {
        const auto previousList    = list_->GetScrollOffset();
        const auto previousHistory = history_->GetScrollOffset();
        requestStarted             = Clock::now();
        const bool batching        = scrollStep >= kWarmupFrames + kPlainSamples;
        const auto anchor          = rolling && batching ? getAnchor() : nullptr;
        const auto anchorText      = anchor ? std::string(anchor->GetMessageText()) : std::string{};
        host.OnPointer({PointerEvent::Type::SCROLL, listPoint.x(), listPoint.y(), 0, 26});
        host.OnPointer({PointerEvent::Type::SCROLL, historyPoint.x(), historyPoint.y(), 0, 31});
        if (list_->GetScrollOffset() <= previousList ||
            history_->GetScrollOffset() <= previousHistory) {
            fail("wheel events did not move both lists");
            return;
        }
        if (batching && rolling) {
            const auto                           modelStarted = Clock::now();
            std::array<float, kLargeRollingRows> heights;
            const auto                           appended = std::span(heights).first(rollingRows);
            double                               retiredHeight = 0;
            for (std::size_t index = 0; index < appended.size(); ++index) {
                const auto retired = *historyHead + index;
                auto&      message = messages[retired % itemCount];
                retiredHeight += message.GetHeight();
                const auto newest = retired + itemCount + 1;
                message.text_     = "追加记录 " + std::to_string(newest);
                message.photo_    = newest % 17 == 0 ? "coast.jpg" : "";
                message.height_   = 0;
                appended[index]   = message.GetHeight();
            }
            *historyHead += appended.size();
            const auto listStarted    = Clock::now();
            const auto expectedOffset = history_->GetScrollOffset() - retiredHeight;
            if (!history_->UpdateSizedItems(
                    appended, appended.size(), ListView::RetainedRowBinding::KEEP) ||
                expectedOffset <= 0 ||
                std::abs(history_->GetScrollOffset() - expectedOffset) > .01 || !anchor ||
                !std::ranges::any_of(
                    history_->GetChildren(),
                    [&](const auto& row) { return row.get() == anchor.get(); }) ||
                anchor->GetMessageText() != anchorText) {
                fail("rolling history did not preserve the surviving row and visual offset");
                return;
            }
            scrollWorkFinished = Clock::now();
            if (phase == Phase::SCROLL) {
                const auto sample    = scrollStep - kWarmupFrames - kPlainSamples;
                batchHeights[sample] = Millis(listStarted - modelStarted);
                batchRefresh[sample] = Millis(scrollWorkFinished - listStarted);
            }
        } else if (batching) {
            const auto& heights        = scrollStep % 2 == 0 ? expandedHeights : compactHeights;
            const auto  heightsStarted = Clock::now();
            if (!history_->SetItemHeights(0, heights)) {
                fail("batch height and content refresh was rejected");
                return;
            }
            const auto refreshStarted = Clock::now();
            if (!history_->RefreshItems(0, heights.size())) {
                fail("batch height and content refresh was rejected");
                return;
            }
            scrollWorkFinished = Clock::now();
            if (phase == Phase::SCROLL) {
                const auto sample    = scrollStep - kWarmupFrames - kPlainSamples;
                batchHeights[sample] = Millis(refreshStarted - heightsStarted);
                batchRefresh[sample] = Millis(scrollWorkFinished - refreshStarted);
            }
        } else {
            scrollWorkFinished = Clock::now();
        }
        ++scrollStep;
    };
    const auto edit = [&] {
        const bool inserting = editStep % 2 == 0;
        if (keyboard) {
            if (!keyboard->Arm(inserting)) {
                fail("keyboard probe could not arm the expected edit");
            } else if (!QueueChatKey(title, inserting, output)) {
                fail("could not queue the expected native key");
            }
            return;
        }
        requestStarted       = Clock::now();
        TextInputEvent event = MakeTextCommand(TextCommand::BACKSPACE);
        if (inserting) {
            event.type_ = TextInputEvent::Type::COMMIT;
            event.text_ = u"测";
        }
        if (!host.OnTextInput(event) || composer_->GetText() != (inserting ? "测" : "")) {
            fail("text input did not reach the focused composer");
            return;
        }
        ++editStep;
    };
    const auto maximize = [&] {
        phase          = Phase::MAXIMIZE;
        requestStarted = Clock::now();
        if (!window.PerformFrameAction(WindowFrameAction::MAXIMIZE)) {
            fail("native maximize request was rejected");
        }
    };
    const auto resize = [&] {
        const auto step     = resizeStep + 1;
        const auto distance = static_cast<int>(std::min(step, kResizeSamples - step));
        const int  width =
            std::lround(initialMetrics.pixel_width_ / initialMetrics.scale_) - 2 * distance;
        const int height =
            std::lround(initialMetrics.pixel_height_ / initialMetrics.scale_) - distance;
        if (!window.RequestDisplayTick([&, width, height](Clock::time_point) {
                requestStarted = Clock::now();
                requestedSize  = SkISize::Make(
                    std::lround(width * initialMetrics.scale_),
                    std::lround(height * initialMetrics.scale_));
                if (!resizeClient(SkISize::Make(width, height), *requestedSize)) {
                    fail("native resize client could not send the requested size");
                }
            })) {
            fail("native display clock could not pace the resize steps");
        }
    };
    const auto finishEditing = [&] {
        memoryBeforeResize = ReadResidentMemory();
        if (resizeClient) {
            phase = Phase::RESIZE;
            resize();
        } else {
            maximize();
        }
    };
    const auto settle = [&] {
        phase = Phase::SETTLE;
        // Sample after the submission observer and the native transaction that delivered it.
        if (!window.RequestDisplayTick([&](Clock::time_point) {
                if (!window.RequestDisplayTick([&](Clock::time_point) {
                        memorySettled = ReadResidentMemory();
                        phase         = Phase::COMPLETE;
                        app.Quit();
                    })) {
                    fail("native display clock could not schedule the settled memory sample");
                }
            })) {
            fail("native display clock could not schedule a post-restore tick");
        }
    };

#if defined(__APPLE__)
    Application::TimerId         keyboardFocusDeadline = 0;
    std::function<void()>        stopWaitingForKeyboard;
    const XOS::Common::ScopeExit cancelKeyboardFocus([&]() noexcept {
        app.CancelTimer(keyboardFocusDeadline);
        if (stopWaitingForKeyboard) {
            stopWaitingForKeyboard();
        }
    });
#endif
    const auto                   watchdog = app.StartTimer(30s, false, [&] {
        if (phase == Phase::FIRST_FRAME) {
            const auto metrics = window.GetMetrics();
            output << "Initial drawable: " << metrics.pixel_width_ << 'x' << metrics.pixel_height_
                   << " pixels at " << metrics.scale_ << "x, output " << metrics.refresh_hz_
                   << " Hz, native display clock "
                   << (window.HasVSync() ? "available" : "unavailable") << '\n';
        }
        fail("no qualifying submission before timeout");
    });
    const XOS::Common::ScopeExit disconnect([&]() noexcept {
        window.SetFrameSubmissionCallback({});
        host.SetDrawTimingEnabled(false);
        app.CancelTimer(watchdog);
    });
    host.SetDrawTimingEnabled(true);
    const auto recordDrawStages = [&](const FrameSubmission& frame, FrameStageSamples& stages) {
        const auto* draw = host.GetLastDrawTiming();
        if (!draw || draw->started_ < frame.surface_ready_ || draw->ended_ > frame.draw_finished_) {
            fail("host did not report timings for the submitted frame");
            return false;
        }
        const std::array durations{
            frame.surface_ready_ - frame.draw_started_,
            draw->started_ - frame.surface_ready_,
            draw->layout_,
            draw->frame_update_,
            draw->native_children_,
            draw->paint_,
            draw->finish_ + (frame.draw_finished_ - draw->ended_),
            frame.submitted_ - frame.draw_finished_};
        for (std::size_t stage = 0; stage < stages.size(); ++stage) {
            stages[stage].push_back(Millis(durations[stage]));
        }
        return true;
    };
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (failed) {
            return;
        }
        if (frame.gpu_readback_ != Clock::duration::zero()) {
            fail("frame submission downloaded GPU pixels");
            return;
        }
        if (keyboard && !keyboard->IsValid()) {
            fail("native key did not produce exactly the expected text change");
            return;
        }
        const auto listCount        = list_->GetRealizedCount();
        const auto historyCount     = history_->GetRealizedCount();
        const auto realizationLimit = [](const ListView& list) {
            return static_cast<std::size_t>(std::ceil(list.GetBounds().height() / kRowHeight)) +
                   kVisibleAllowance;
        };
        if (!listCount || !historyCount || listCount > realizationLimit(*list_) ||
            historyCount > realizationLimit(*history_)) {
            fail("realized row count outside the viewport-sized bounds");
            return;
        }
        peakList            = std::max(peakList, listCount);
        peakHistory         = std::max(peakHistory, historyCount);
        const auto& metrics = frame.metrics_;
        const auto  layout  = root_->GetBounds();
        if (phase != Phase::FIRST_FRAME && !window.HasVSync()) {
            fail("native display clock became unavailable");
            return;
        }
        if (frame.render_mode_ != renderMode) {
            fail(phase == Phase::FIRST_FRAME ? "first submission used a fallback renderer"
                                             : "renderer changed during the measured workload");
            return;
        }
        if (std::abs(layout.width() * metrics.scale_ - metrics.pixel_width_) > 1 ||
            std::abs(layout.height() * metrics.scale_ - metrics.pixel_height_) > 1) {
            fail("submitted geometry did not match the view layout");
            return;
        }

        switch (phase) {
        case Phase::FIRST_FRAME: {
            if (!window.HasVSync()) {
                output << "Initial drawable: " << metrics.pixel_width_ << 'x'
                       << metrics.pixel_height_ << " pixels at " << metrics.scale_ << "x, output "
                       << metrics.refresh_hz_ << " Hz\n";
                fail("no native display clock for the initial drawable");
                return;
            }
            const auto listCenter    = FindViewportCenter(*root_, *list_);
            const auto historyCenter = FindViewportCenter(*root_, *history_);
            if (!listCenter || !historyCenter) {
                fail("one or both list viewports are empty");
                return;
            }
            initialMetrics     = metrics;
            listPoint          = *listCenter;
            historyPoint       = *historyCenter;
            firstFrame         = Millis(frame.submitted_ - loadStart);
            previousSubmission = frame.submitted_;
            phase              = Phase::SCROLL;
            scroll();
            break;
        }
        case Phase::SCROLL:
            // Wayland may deliver the output enter event after the initial buffer commit.
            if (initialMetrics.refresh_hz_ <= 0 && metrics.refresh_hz_ > 0) {
                initialMetrics.refresh_hz_ = metrics.refresh_hz_;
            }
            if (scrollStep > kWarmupFrames) {
                const auto sample       = scrollStep - kWarmupFrames - 1;
                if (!recordDrawStages(frame, sample < kPlainSamples ? plainStages : batchStages)) {
                    return;
                }
                scrollIntervals[sample] = Millis(frame.submitted_ - previousSubmission);
                scrollLatency[sample]   = Millis(frame.submitted_ - requestStarted);
                scrollAcquire[sample]   = Millis(frame.surface_ready_ - frame.draw_started_);
                scrollDraw[sample]      = Millis(frame.draw_finished_ - frame.surface_ready_);
                scrollSubmit[sample]    = Millis(frame.submitted_ - frame.draw_finished_);
                scrollReadback[sample]  = Millis(frame.gpu_readback_);
                scrollHandoff[sample]   = scrollSubmit[sample] - scrollReadback[sample];
                scrollWork[sample]      = Millis(scrollWorkFinished - requestStarted) +
                                     Millis(frame.submitted_ - frame.draw_started_);
                pacedScroll += frame.display_paced_;
                if (const auto& tick = frame.display_tick_) {
                    if (tick->requested_ > tick->received_ ||
                        tick->received_ > frame.draw_started_) {
                        fail("observed native tick timestamps were out of order");
                        return;
                    }
                    scrollTickWait[observedScrollTicks] =
                        Millis(tick->received_ - tick->requested_);
                    scrollTickDispatch[observedScrollTicks++] =
                        Millis(frame.draw_started_ - tick->received_);
                    if (const auto elapsed = GetNativeTickInterval(previousScrollTick, tick)) {
                        scrollNativeIntervals[nativeIntervals++] = *elapsed;
                    }
                    if (previousScrollTick && previousScrollTick->sequence_ && tick->sequence_ &&
                        *tick->sequence_ > *previousScrollTick->sequence_) {
                        ++counterIntervals;
                        multiPeriodIntervals +=
                            *tick->sequence_ - *previousScrollTick->sequence_ > 1;
                    }
                }
            }
            previousScrollTick = frame.display_tick_;
            previousSubmission = frame.submitted_;
            if (scrollStep < kWarmupFrames + kScrollSamples) {
                scroll();
            } else if (!pacedScroll || !composer_->RequestFocus()) {
                fail("no display-paced scroll frame or composer could not gain focus");
            } else {
                phase = Phase::EDIT;
#if defined(__APPLE__)
                if (keyboard) {
                    keyboardFocusDeadline = app.StartTimer(
                        4s, false, [&] { fail(GetAppKitChatKeyboardFocusDetails(title)); });
                    stopWaitingForKeyboard = AwaitAppKitChatKeyboard(title, [&] {
                        app.CancelTimer(keyboardFocusDeadline);
                        auto stopWaiting =
                            std::exchange(stopWaitingForKeyboard, std::function<void()>{});
                        stopWaiting();
                        if (failed) {
                            return;
                        }
                        if (!composer_->RequestFocus()) {
                            fail("composer could not regain focus in the active window");
                            return;
                        }
                        edit();
                    });
                    if (!keyboardFocusDeadline || !stopWaitingForKeyboard) {
                        fail("could not observe AppKit keyboard focus");
                    }
                    break;
                }
#endif
                edit();
            }
            break;
        case Phase::EDIT:
            if (keyboard) {
                const auto sample = keyboard->ObserveFrame(frame);
                if (!sample) {
                    break;
                }
                if (!recordDrawStages(frame, idleStages)) {
                    return;
                }
                idleKeyboard[editStep++] = *sample;
                if (editStep == kEditSamples) {
                    phase              = Phase::EDIT_AND_SCROLL;
                    editStep           = 0;
                    previousSubmission = frame.submitted_;
                    scroll();
                } else {
                    edit();
                }
            } else {
                editLatency[editStep - 1] = Millis(frame.submitted_ - requestStarted);
                if (editStep < kEditSamples) {
                    edit();
                } else {
                    finishEditing();
                }
            }
            break;
        case Phase::EDIT_AND_SCROLL: {
            if (!recordDrawStages(frame, mixedStages)) {
                return;
            }
            const auto interval = Millis(frame.submitted_ - previousSubmission);
            const auto listWork = Millis(scrollWorkFinished - requestStarted);
            const auto nativeInterval =
                GetNativeTickInterval(previousMixedTick, frame.display_tick_);
            mixedIntervals.push_back(interval);
            if (nativeInterval) {
                mixedNativeIntervals.push_back(*nativeInterval);
            }
            previousMixedTick  = frame.display_tick_;
            previousSubmission = frame.submitted_;
            double activeWork  = listWork + Millis(frame.submitted_ - frame.draw_started_);
            if (const auto sample = keyboard->ObserveFrame(frame)) {
                activeWork += Millis(sample->edit_work_);
                mixedKeyboard[editStep++] = *sample;
            }
            mixedWork.push_back(activeWork);
            if (!slowestMixedFrame || interval > longestMixedInterval) {
                slowestMixedFrame          = frame;
                longestMixedInterval       = interval;
                slowestMixedListWork       = listWork;
                slowestMixedNativeInterval = nativeInterval;
            }
            if (editStep == kEditSamples) {
                finishEditing();
            } else {
                scroll();
                if (!failed && mixedIntervals.size() % kMixedKeySpacing == 0 &&
                    !keyboard->IsPending()) {
                    edit();
                }
            }
            break;
        }
        case Phase::RESIZE:
            if (requestedSize == SkISize::Make(metrics.pixel_width_, metrics.pixel_height_)) {
                if (!recordDrawStages(frame, resizeStages)) {
                    return;
                }
                requestedSize.reset();
                resizeLatency[resizeStep] = Millis(frame.submitted_ - requestStarted);
                resizeAcquire[resizeStep] = Millis(frame.surface_ready_ - frame.draw_started_);
                resizeDraw[resizeStep]    = Millis(frame.draw_finished_ - frame.surface_ready_);
                resizeSubmit[resizeStep]  = Millis(frame.submitted_ - frame.draw_finished_);
                if (frame.geometry_changed_ && *frame.geometry_changed_ >= requestStarted) {
                    resizeAfterConfigure[observedResizeConfigs++] =
                        Millis(frame.submitted_ - *frame.geometry_changed_);
                }
                pacedResize += frame.display_paced_;
                if (++resizeStep == kResizeSamples) {
                    memoryAfterContinuousResize = ReadResidentMemory();
                    maximize();
                } else {
                    resize();
                }
            } else if (requestedSize) {
                ++intermediateResizeFrames;
            }
            break;
        case Phase::MAXIMIZE:
            if (!SameGeometry(metrics, initialMetrics)) {
                memoryAfterMaximize = ReadResidentMemory();
                maximizedMetrics    = metrics;
                maximizeMs          = Millis(frame.submitted_ - requestStarted);
                phase               = Phase::RESTORE;
                requestStarted      = Clock::now();
                if (!window.PerformFrameAction(WindowFrameAction::RESTORE)) {
                    fail("native restore request was rejected");
                }
            }
            break;
        case Phase::RESTORE:
            if (SameGeometry(metrics, initialMetrics)) {
                restoreMs          = Millis(frame.submitted_ - requestStarted);
                memoryAfterRestore = ReadResidentMemory();
                if (rolling) {
                    phase = Phase::ROLLING_TAIL;
                    history_->ScrollToIndex(itemCount - 1);
                    break;
                }
                settle();
            }
            break;
        case Phase::ROLLING_TAIL: {
            const auto newest = "追加记录 " + std::to_string(*historyHead + itemCount);
            if (std::ranges::none_of(history_->GetChildren(), [&](const auto& child) {
                    const auto* row = dynamic_cast<const MessageRow*>(child.get());
                    return row && row->GetMessageText() == newest;
                })) {
                fail("the final viewport did not show the newest appended message");
                return;
            }
            settle();
            break;
        }
        case Phase::SETTLE:   break;
        case Phase::COMPLETE: break;
        }
    });
    app.Run();
    if (failed || phase != Phase::COMPLETE) {
        if (!failed) {
            output << "Native event loop exited during " << GetPhaseName(phase) << '\n';
        }
        return false;
    }

    if (!memoryBefore.peak_ || !memoryWithModel.peak_ || !memoryBeforeResize.peak_ ||
        !memoryAfterMaximize.peak_ || !memoryAfterRestore.peak_ || !memorySettled.peak_ ||
        (resizeStep != 0 && !memoryAfterContinuousResize.peak_)) {
        output << "Native benchmark could not read the process peak resident size.\n";
        return false;
    }
    const auto period =
        1000.0 / (initialMetrics.refresh_hz_ > 0 ? initialMetrics.refresh_hz_ : 60.0);
    bool performancePassed = true;
    if (verifyPerformance && initialMetrics.refresh_hz_ <= 0) {
        output << "Cannot verify performance without a reported output refresh rate.\n";
        performancePassed = false;
    }
    const auto checkP95 = [&](std::string_view label, double p95, double limit) {
        if (verifyPerformance && p95 > limit) {
            output << "Performance budget exceeded for " << label << " (p95 " << p95
                   << " ms, limit " << limit << " ms).\n";
            performancePassed = false;
        }
    };
    const auto reportDrawStages = [&](std::string_view label, FrameStageSamples& stages) {
        if (stages.front().empty()) {
            return;
        }
        output << "Frame stages / " << label << '\n';
        for (std::size_t stage = 0; stage < stages.size(); ++stage) {
            ReportSamples(output, "  " + std::string(kDrawStages[stage]), stages[stage], period);
        }
    };
    output << std::fixed << std::setprecision(2) << GetBackendName(app.GetBackend())
           << " submissions, " << itemCount << " rows per list, " << initialMetrics.pixel_width_
           << 'x' << initialMetrics.pixel_height_ << " pixels at " << initialMetrics.scale_
           << "x, output " << initialMetrics.refresh_hz_ << " Hz\n"
           << "Skia renderer: " << (renderMode == RenderMode::GPU ? "GPU" : "CPU") << '\n'
           << "Model load: " << Millis(dataReady - loadStart)
           << " ms, load to first submit: " << firstFrame << " ms\n"
           << "Display-paced scroll frames: " << pacedScroll << '/' << kScrollSamples << '\n';
    output << std::setprecision(3);
    reportDrawStages("scroll", plainStages);
    reportDrawStages("scroll and batch update", batchStages);
    reportDrawStages("idle keyboard", idleStages);
    reportDrawStages("scroll, batch update and keyboard", mixedStages);
    reportDrawStages("continuous resize", resizeStages);
    output << std::setprecision(2);
    ReportSamples(output, "Scroll wheel to submit", scrollLatency, period);
    ReportSamples(
        output,
        "Scroll drawable acquisition",
        std::span(scrollAcquire).first(kPlainSamples),
        period);
    ReportSamples(
        output, "Scroll Skia draw work", std::span(scrollDraw).first(kPlainSamples), period);
    ReportSamples(
        output,
        "Scroll backend submission work",
        std::span(scrollSubmit).first(kPlainSamples),
        period);
    ReportSamples(output, "Scroll GPU readback", scrollReadback, period);
    ReportSamples(output, "Scroll submission excluding readback", scrollHandoff, period);
    if (observedScrollTicks) {
        ReportSamples(
            output,
            "Scroll native tick wait",
            std::span(scrollTickWait).first(observedScrollTicks),
            period);
        ReportSamples(
            output,
            "Scroll tick receipt to draw",
            std::span(scrollTickDispatch).first(observedScrollTicks),
            period);
    }
    if (counterIntervals) {
        output << "Native counter gaps spanning more than one refresh: " << multiPeriodIntervals
               << '/' << counterIntervals << '\n';
    }
    if (nativeIntervals) {
        ReportSamples(
            output,
            "Scroll native timestamp intervals",
            std::span(scrollNativeIntervals).first(nativeIntervals),
            period * 1.5);
    }
    // Report the work paired with the longest interval before percentile sorting shuffles it.
    const auto worstBatch =
        std::max_element(scrollIntervals.begin() + kPlainSamples, scrollIntervals.end());
    const auto worstBatchIndex = static_cast<std::size_t>(worstBatch - scrollIntervals.begin());
    output << "Longest batch update interval: " << *worstBatch << " ms, active work "
           << scrollWork[worstBatchIndex] << " ms\n";
    performancePassed &= ReportCadence(
        output,
        "Scroll submit interval",
        std::span(scrollIntervals).first(kPlainSamples),
        period,
        verifyPerformance);
    performancePassed &= ReportCadence(
        output,
        "Scroll with batch update submit interval",
        std::span(scrollIntervals).subspan(kPlainSamples),
        period,
        verifyPerformance);
    if (rolling) {
        output << "Rolling history: " << *historyHead << " records appended and retired in "
               << *historyHead / rollingRows << " validated batches of " << rollingRows << '\n';
    }
    ReportSamples(
        output,
        rolling ? "Rolling batch model update" : "Batch height update",
        batchHeights,
        period);
    ReportSamples(
        output,
        rolling ? "Rolling batch list update and anchor check" : "Batch content refresh",
        batchRefresh,
        period);
    ReportSamples(
        output,
        "Batch drawable acquisition",
        std::span(scrollAcquire).subspan(kPlainSamples),
        period);
    ReportSamples(
        output, "Batch Skia draw work", std::span(scrollDraw).subspan(kPlainSamples), period);
    ReportSamples(
        output,
        "Batch backend submission work",
        std::span(scrollSubmit).subspan(kPlainSamples),
        period);
    const auto batchP95 = ReportSamples(
        output,
        "Scroll with batch update active work",
        std::span(scrollWork).subspan(kPlainSamples),
        period);
    checkP95("scroll and batch update work", batchP95, period);
    if (keyboard) {
        const auto idleP95  = ReportKeyboardSamples(output, "Idle", idleKeyboard, period);
        const auto mixedP95 = ReportKeyboardSamples(output, "Loaded", mixedKeyboard, period);
        checkP95("idle keyboard dispatch to submit", idleP95, 2 * period);
        checkP95("loaded keyboard dispatch to submit", mixedP95, 2 * period);
        const auto mixedWorkP95 = ReportSamples(
            output, "Scroll with keyboard and batch update active work", mixedWork, period);
        checkP95("scroll, keyboard and batch update work", mixedWorkP95, period);
        if (slowestMixedFrame) {
            const auto& frame = *slowestMixedFrame;
            output << "Longest mixed interval: " << longestMixedInterval << " ms, list work "
                   << slowestMixedListWork << " ms, acquisition "
                   << Millis(frame.surface_ready_ - frame.draw_started_) << " ms, draw "
                   << Millis(frame.draw_finished_ - frame.surface_ready_) << " ms, submission "
                   << Millis(frame.submitted_ - frame.draw_finished_) << " ms";
            if (slowestMixedNativeInterval) {
                output << ", native interval " << *slowestMixedNativeInterval << " ms";
            }
            if (const auto& tick = frame.display_tick_) {
                output << ", tick wait " << Millis(tick->received_ - tick->requested_)
                       << " ms, tick receipt to draw "
                       << Millis(frame.draw_started_ - tick->received_) << " ms";
            }
            output << '\n';
        }
        if (!mixedNativeIntervals.empty()) {
            ReportSamples(
                output,
                "Scroll with keyboard and batch update native timestamp intervals",
                mixedNativeIntervals,
                period * 1.5);
        }
        performancePassed &= ReportCadence(
            output,
            "Scroll with keyboard and batch update submit interval",
            mixedIntervals,
            period,
            verifyPerformance);
    } else {
        ReportSamples(output, "Text edit to submit", editLatency, period);
    }
    if (resizeStep) {
        output << "Display-paced matching resize frames: " << pacedResize << '/' << resizeStep
               << ", other submissions while waiting for resize: " << intermediateResizeFrames
               << '\n';
        const auto resizeP95 =
            ReportSamples(output, "Resize request to submit", resizeLatency, period);
        checkP95("resize request to submit", resizeP95, 2 * period);
        ReportSamples(output, "Resize surface acquisition", resizeAcquire, period);
        ReportSamples(output, "Resize drawing", resizeDraw, period);
        ReportSamples(output, "Resize backend submission", resizeSubmit, period);
        if (observedResizeConfigs) {
            ReportSamples(
                output,
                "Native geometry notification to resize submit",
                std::span(resizeAfterConfigure).first(observedResizeConfigs),
                period);
        }
    }
    output << "Maximize to " << maximizedMetrics.pixel_width_ << 'x'
           << maximizedMetrics.pixel_height_ << " submit: " << maximizeMs
           << " ms, restore submit: " << restoreMs << " ms\n";
    const std::pair<std::string_view, ResidentMemory> memoryMilestones[]{
        {           "before model",                memoryBefore},
        {            "after model",             memoryWithModel},
        {  "after scroll and edit",          memoryBeforeResize},
        {"after continuous resize", memoryAfterContinuousResize},
        {         "after maximize",         memoryAfterMaximize},
        {          "after restore",          memoryAfterRestore},
        {"after two display ticks",               memorySettled}
    };
    ReportResidentMemory(
        output, "Peak process resident memory (MiB), ", memoryMilestones, &ResidentMemory::peak_);
    ReportResidentMemory(
        output,
        "Current process resident memory (MiB), ",
        memoryMilestones,
        &ResidentMemory::current_);
    ReportResidentMemory(
        output,
        "AppKit process memory footprint (MiB), ",
        memoryMilestones,
        &ResidentMemory::footprint_);
    output << "Peak realized rows: " << peakList << " conversations + " << peakHistory
           << " messages\n";
    if (verifyPerformance && performancePassed) {
        output << "Native performance budgets passed.\n";
    }
    return performancePassed;
}

}

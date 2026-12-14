/**
 * @file queue.cc
 * @brief Exercise deterministic frame dispatch without a running compositor.
 */

#include "../../components/request-animation-frame/animation.h"
#include "../../components/request-animation-frame/platform/backend.h"

#include <cstdlib>

namespace XOS::Animation {

namespace {

/**
 * @brief Number of notifications revoked after the last cancellation.
 */
int revoked = 0;

/**
 * @brief Last armed ticket, number of native requests and injected scheduling result.
 */
Detail::RequestId latest = 0;
int               count  = 0;
DisplayStatus     result = DisplayStatus::OK;

/**
 * @brief Check a contract even in release builds.
 * @param condition Required invariant.
 */
void Check(bool condition) {
    if (!condition) {
        std::abort();
    }
}
}

/**
 * @brief Find the application window on the UI thread.
 * @param window Receives a borrowed handle valid until native destruction on success.
 * @return OK, NOT_FOUND when no window exists, or UNSUPPORTED.
 */
[[nodiscard]] DisplayStatus GetDefaultWindow(void*& window) {
    window = &count;
    return DisplayStatus::OK;
}

/**
 * @brief Model a focused secondary window and a separate primary output.
 * @param display Receives the selected monitor snapshot.
 * @param window Null selects the primary monitor. The default window is on the secondary.
 * @return OK for either simulated output.
 */
[[nodiscard]] DisplayStatus GetWindowDisplay(Display& display, void* window) {
    display.primary_ = !window;
    display.id_      = window ? 2 : 1;
    return DisplayStatus::OK;
}

/**
 * @brief Verify that the shortcut forwards the primary ID and original window.
 * @param id Requested output.
 * @param window Explicit handle or null for default placement.
 * @return OK after checking the request.
 */
[[nodiscard]] DisplayStatus MoveWindowToDisplay(DisplayId id, void* window) {
    Check(id == 1 && (!window || window == &count));
    return DisplayStatus::OK;
}

namespace Detail {
/**
 * @brief Arm one native frame notification on the calling UI thread.
 * @param ticket Unique batch identifier to pass to Deliver asynchronously.
 * @param window Borrowed native window or null for the default source.
 * @return OK when armed or a platform error.
 */
[[nodiscard]] DisplayStatus Schedule(RequestId ticket, void* window) {
    Check(window == nullptr || window == &count);
    SetCancellation(ticket, [] { ++revoked; });
    latest = ticket;
    ++count;
    return result;
}
}

}

/**
 * @brief Verify lifecycle, cancellation, grouping and failure paths.
 * @return Zero after all invariants hold.
 */
int main() {
    using namespace XOS::Animation;

    /*
     * A null display query selects primary, while a null window predicate resolves
     * the active application window even when it is on the secondary monitor.
     */
    Display primaryDisplay;
    bool    onPrimary = true;
    Check(GetPrimaryDisplay(primaryDisplay) == DisplayStatus::OK && primaryDisplay.id_ == 1);
    Check(IsWindowOnPrimaryDisplay(onPrimary) == DisplayStatus::OK && !onPrimary);
    Check(MoveWindowToPrimaryDisplay() == DisplayStatus::OK);
    Check(MoveWindowToPrimaryDisplay(&count) == DisplayStatus::OK);

    /*
     * The second registration is cancelled by the first after the frame is detached.
     */
    FrameHandle first, second, next;
    int         calls = 0;
    Check(GetAnimationFrameStatus(first) == FrameState::INVALID);
    Check(GetAnimationFrameStatus(RequestAnimationFrame({})) == FrameState::INVALID);
    first  = RequestAnimationFrame([&](double time) {
        Check(time == 12.5 && ++calls == 1);
        Check(GetAnimationFrameStatus(first) == FrameState::RUNNING);
        CancelAnimationFrame(second);
        next = RequestAnimationFrame([&](double later) { Check(later == 25 && ++calls == 3); });
    });
    second = RequestAnimationFrame([](double) { std::abort(); });
    (void)RequestAnimationFrame([&](double time) { Check(time == 12.5 && ++calls == 2); });
    Check(count == 1);
    Detail::Deliver(latest, 12.5);
    Check(count == 2 && calls == 2);
    Check(GetAnimationFrameStatus(first) == FrameState::COMPLETED);
    Check(GetAnimationFrameStatus(second) == FrameState::CANCELLED);
    Check(GetAnimationFrameStatus(next) == FrameState::PENDING);
    Detail::Deliver(latest, 25);
    Check(calls == 3);

    /*
     * A stale source must not consume the next request after cancellation.
     */
    auto       primary        = RequestAnimationFrame([&](double) { ++calls; });
    const auto primaryTicket  = latest;
    auto       explicitWindow = RequestAnimationFrame([](double) { std::abort(); }, &count);
    Check(latest != primaryTicket);
    CancelAnimationFrame(primary);
    CancelAnimationFrame(explicitWindow);
    auto       pending = RequestAnimationFrame([](double) { std::abort(); });
    auto       copy    = pending;
    const auto stale   = latest;
    CancelAnimationFrame(copy);
    CancelAnimationFrame(pending);
    Check(GetAnimationFrameStatus(pending) == FrameState::CANCELLED);
    auto live = RequestAnimationFrame([&](double) { ++calls; });
    Detail::Deliver(stale, 30);
    Check(calls == 3);
    Detail::Deliver(latest, 40);
    Check(calls == 4);

    /*
     * Failed scheduling must release its queue for subsequent requests.
     */
    auto interrupted = RequestAnimationFrame([](double) { std::abort(); });
    Detail::Fail(latest);
    Check(GetAnimationFrameStatus(interrupted) == FrameState::FAILED);
    result = DisplayStatus::UNSUPPORTED;
    Check(GetAnimationFrameStatus(RequestAnimationFrame([](double) {})) == FrameState::UNSUPPORTED);
    result = DisplayStatus::FAILED;
    Check(GetAnimationFrameStatus(RequestAnimationFrame([](double) {})) == FrameState::FAILED);
    /*
     * Cancel a large batch in reverse order and require a single native revocation.
     */
    result                          = DisplayStatus::OK;
    const auto               before = revoked;
    std::vector<FrameHandle> handles;
    for (int i = 0; i < 10000; ++i) {
        handles.push_back(RequestAnimationFrame([](double) { std::abort(); }));
    }
    while (!handles.empty()) {
        CancelAnimationFrame(handles.back());
        handles.pop_back();
    }
    Check(revoked == before + 1);
    Detail::Deliver(latest, 50);

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    /*
     * One failing callback cannot prevent later callbacks from running.
     */
    auto failed   = RequestAnimationFrame([](double) { throw 1; });
    auto survivor = RequestAnimationFrame([](double) {});
    Detail::Deliver(latest, 60);
    Check(GetAnimationFrameStatus(failed) == FrameState::FAILED);
    Check(GetAnimationFrameStatus(survivor) == FrameState::COMPLETED);
#endif
    /*
     * A zero first timestamp is valid. Restart from the callback and ensure the
     * original run does not submit a second continuation after the restart.
     */
    Animation loop;
    Check(!loop.IsRunning() && loop.State() == FrameState::INVALID);
    int        ticks      = 0;
    const auto startCount = count;
    Check(
        loop.Start(
            [&](double now, double delta) {
                Check(loop.IsRunning() && loop.State() == FrameState::RUNNING);
                ++ticks;
                if (ticks == 1) {
                    Check(now == 0 && delta == 0);
                    return;
                }
                Check(now == 16 && delta == 16);
                loop.Start([&](double time, double elapsed) {
                    Check(time == 40 && elapsed == 0);
                    ++ticks;
                    loop.Stop();
                });
            },
            &count) == FrameState::PENDING);
    Detail::Deliver(latest, 0);
    Detail::Deliver(latest, 16);
    Detail::Deliver(latest, 40);
    Check(ticks == 3 && count == startCount + 3 && !loop.IsRunning());
    Check(loop.State() == FrameState::CANCELLED);
    loop.Stop();

    /*
     * Destruction before delivery cancels the native request. Destruction inside the
     * callback must neither access a dead owner nor queue another frame.
     */
    auto owner = std::make_unique<Animation>();
    owner->Start([](double, double) { std::abort(); });
    const auto abandoned = latest;
    owner.reset();
    Detail::Deliver(abandoned, 50);
    owner = std::make_unique<Animation>();
    owner->Start([&](double, double) { owner.reset(); });
    const auto finalTicket = latest;
    Detail::Deliver(finalTicket, 60);
    Check(!owner && latest == finalTicket);

    /*
     * A failed successor must leave playback stopped and expose the backend error.
     */
    loop.Start([](double, double) {});
    result = DisplayStatus::FAILED;
    Detail::Deliver(latest, 70);
    Check(loop.State() == FrameState::FAILED && !loop.IsRunning());
    result = DisplayStatus::UNSUPPORTED;
    Check(loop.Start([](double, double) {}) == FrameState::UNSUPPORTED);
    Check(loop.Start({}) == FrameState::INVALID);
    return 0;
}

/**
 * @file stream-tests.cc
 * @brief Exercises the public stream lifecycle with deterministic native-worker responses.
 */

#include <components/hooker/backend/session.h>

#include <components/hooker/backend/keys.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <thread>

namespace XOS::Hooker {

namespace {

using namespace std::chrono_literals;

/**
 * @brief Abort the test with a diagnostic if an expected condition fails.
 * @param condition Result of the check.
 * @param description Behavior under test.
 */
void Require(bool condition, const char* description) {
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Verify invalid options and errors before native readiness.
 */
void TestStartup() {
    const auto invalid = Hook::Start({.queue_capacity_ = 0});
    Require(!invalid && invalid.GetError().code_ == ErrorCode::INVALID_ARGUMENT, "zero capacity");
    const auto invalidDevice = Hook::Start({.devices_ = static_cast<Devices>(-1)});
    Require(
        !invalidDevice && invalidDevice.GetError().code_ == ErrorCode::INVALID_ARGUMENT,
        "unknown input sources");
    const auto denied = Hook::Start({.devices_ = Devices::KEYBOARD});
    Require(
        !denied && denied.GetError().code_ == ErrorCode::PERMISSION_DENIED &&
            denied.GetError().native_code_ == 42,
        "startup failure preserves native diagnostic");
}

/**
 * @brief Verify the one-call API validates handlers and preserves startup failures.
 */
void TestListen() {
    const auto missing = Hook::Listen({});
    Require(
        !missing && missing.GetError().code_ == ErrorCode::INVALID_ARGUMENT,
        "listen rejects an empty callback");

    const auto denied =
        Hook::Listen([](const Event&) { return false; }, {.devices_ = Devices::KEYBOARD});
    Require(
        !denied && denied.GetError().code_ == ErrorCode::PERMISSION_DENIED,
        "listen preserves startup failures");

    std::size_t calls    = 0;
    const auto  consumer = std::this_thread::get_id();
    const auto  done     = Hook::Listen(
        [&calls, consumer](const Event& event) {
            ++calls;
            Require(consumer == std::this_thread::get_id(), "callback runs on caller thread");
            Require(event.button_ == 1, "listen receives the first queued event");
            return false;
        },
        {.devices_ = Devices::MOUSE});
    Require(done && calls == 1, "false ends listen successfully after one callback");

    const auto overflow = Hook::Listen(
        [&calls](const Event&) {
            ++calls;
            return true;
        },
        {.devices_ = Devices::MOUSE, .queue_capacity_ = 1});
    Require(
        !overflow && overflow.GetError().code_ == ErrorCode::QUEUE_OVERFLOW && calls == 1,
        "listen surfaces overflow before delivering further input");
}

/**
 * @brief Verify that equivalent native keys agree and unrelated events cannot match shortcuts.
 */
void TestPhysicalKeys() {
    using namespace Detail;

    Require(
        TranslateScanCode(1, false) == Key::ESCAPE && TranslateQuartzKey(0x35) == Key::ESCAPE &&
            TranslateXkbName("ESC") == Key::ESCAPE,
        "escape has the same identity across backends");
    Require(
        TranslateScanCode(0x1c, false) == Key::ENTER &&
            TranslateScanCode(0x1c, true) == Key::KEYPAD_ENTER &&
            TranslateXkbName("KPEN") == Key::KEYPAD_ENTER,
        "the E0 bit distinguishes keypad enter");
    Require(
        TranslateScanCode(0x1e, false) == Key::A && TranslateQuartzKey(0) == Key::A &&
            TranslateXkbName("AC01") == Key::A,
        "the A position is independent of keyboard layout");
    Require(
        TranslateScanCode(0x4b, false) == Key::UNKNOWN &&
            TranslateScanCode(0x4b, true) == Key::ARROW_LEFT &&
            TranslateQuartzKey(999) == Key::UNKNOWN && TranslateXkbName("I999") == Key::UNKNOWN,
        "unknown and keypad positions do not alias portable keys");

    Event event;
    event.key_ = Key::ESCAPE;
    Require(event.IsKeyDown(Key::ESCAPE), "known key matches key-down");
    event.type_ = EventType::KEY_UP;
    Require(!event.IsKeyDown(Key::ESCAPE), "key-up does not match key-down");
    Require(!Event{}.IsKeyDown(Key::UNKNOWN), "unknown cannot be used as a shortcut");
}

/**
 * @brief Verify that optional coalescing retains latest positions and button ordering.
 */
void TestMotionCoalescing() {
    Detail::Session session({.queue_capacity_ = 3, .coalesce_motion_ = true});
    Event           motion;
    motion.type_ = EventType::MOUSE_MOVE;

    // Each run of adjacent moves fits in one slot and a click separates the runs.
    for (const auto x : std::array{1.0, 2.0}) {
        motion.position_ = Point{x, 0};
        session.Publish(motion);
    }
    Event click;
    click.type_ = EventType::MOUSE_DOWN;
    session.Publish(click);
    for (const auto x : std::array{3.0, 4.0}) {
        motion.position_ = Point{x, 0};
        session.Publish(motion);
    }

    const auto first  = session.Next(0ms);
    const auto middle = session.Next(0ms);
    const auto last   = session.Next(0ms);
    Require(
        first && first.GetValue() && first.GetValue()->position_ &&
            first.GetValue()->position_->x_ == 2,
        "first move retains its latest position");
    Require(
        middle && middle.GetValue() && middle.GetValue()->type_ == EventType::MOUSE_DOWN,
        "click remains between the two motion runs");
    Require(
        last && last.GetValue() && last.GetValue()->position_ &&
            last.GetValue()->position_->x_ == 4,
        "second move retains its latest position");
}

/**
 * @brief Verify bounded history continues to report lost events when coalescing is disabled.
 */
void TestRawMotionOverflow() {
    Detail::Session session({.queue_capacity_ = 1});
    Event           motion;
    motion.type_ = EventType::MOUSE_MOVE;
    session.Publish(motion);
    session.Publish(motion);

    const auto next = session.Next(0ms);
    Require(
        !next && next.GetError().code_ == ErrorCode::QUEUE_OVERFLOW,
        "raw pointer motion still reports dropped events");
}

/**
 * @brief Verify that overflow is signaled before the retained tail and terminal failure.
 */
void TestOverflow() {
    auto started = Hook::Start({.devices_ = Devices::MOUSE, .queue_capacity_ = 2});
    Require(static_cast<bool>(started), "overflow session opened");
    auto& hook = *started.GetValue();

    const auto overflow = hook.Next();
    Require(
        !overflow && overflow.GetError().code_ == ErrorCode::QUEUE_OVERFLOW,
        "overflow reported before queued events");
    for (const auto expected : {2U, 3U}) {
        const auto result = hook.Next();
        Require(
            result && result.GetValue() && result.GetValue()->button_ == expected &&
                result.GetValue()->received_at_ <= std::chrono::steady_clock::now(),
            "retained events remain in FIFO order");
    }
    const auto ended = hook.Next();
    Require(
        !ended && ended.GetError().code_ == ErrorCode::BACKEND_DISCONNECTED,
        "terminal result follows retained input");
}

/**
 * @brief Verify polling, finite waits, and Stop() racing with multiple blocked readers.
 */
void TestStop() {
    auto started = Hook::Start();
    Require(static_cast<bool>(started), "idle session opened");
    auto& hook = *started.GetValue();

    const auto polled = hook.Next(-1ms);
    Require(polled && !polled.GetValue(), "negative timeout polls");
    const auto timed = hook.Next(2ms);
    Require(timed && !timed.GetValue(), "finite wait times out");

    auto first  = std::async(std::launch::async, [&hook] { return hook.Next(); });
    auto second = std::async(std::launch::async, [&hook] { return hook.Next(); });
    Require(first.wait_for(2ms) == std::future_status::timeout, "reader waits for input");
    Require(second.wait_for(2ms) == std::future_status::timeout, "second reader waits for input");

    auto dispatched = std::async(std::launch::async, [&hook] {
        return hook.Dispatch([](const Event&) {
            Require(false, "idle dispatch should not invoke a callback");
            return false;
        });
    });

    auto concurrentStop = std::async(std::launch::async, [&hook] { hook.Stop(); });
    hook.Stop();
    concurrentStop.get();
    const auto firstResult  = first.get();
    const auto secondResult = second.get();
    Require(
        !firstResult && firstResult.GetError().code_ == ErrorCode::STOPPED,
        "stop wakes the first reader");
    Require(
        !secondResult && secondResult.GetError().code_ == ErrorCode::STOPPED,
        "stop wakes all readers");

    // Reopening and destroying without an explicit Stop() uses the same clean lifecycle.
    const auto reopened = Hook::Start();
    Require(static_cast<bool>(reopened), "a session can be reopened");
}

}  // namespace

namespace Detail {

/**
 * @brief Supply immediate, overflowing, or idle startup scenarios for the real stream.
 * @param session Session being exercised by the deterministic producer.
 * @return A simulated terminal state.
 */
Error Run(Session& session) noexcept {
    switch (session.GetDevices()) {
    case Devices::KEYBOARD: return {ErrorCode::PERMISSION_DENIED, "Simulated native denial.", 42};
    case Devices::MOUSE:
        // Buffer all three before releasing Start() so the overflow assertion is deterministic.
        for (const auto button : {1U, 2U, 3U}) {
            Event event;
            event.type_   = EventType::MOUSE_DOWN;
            event.button_ = button;
            session.Publish(event);
        }
        session.SetReady();
        return {ErrorCode::BACKEND_DISCONNECTED, "Simulated desktop disconnect."};
    case Devices::KEYBOARD_AND_MOUSE:
        session.SetReady();
        while (!session.IsStopping()) {
            std::this_thread::sleep_for(1ms);
        }
        return kStopped;
    }
    return {ErrorCode::SYSTEM_ERROR, "Unexpected test case."};
}

}  // namespace Detail

}  // namespace XOS::Hooker

/**
 * @brief Run the deterministic stream regression cases.
 * @return Zero if all checks pass.
 */
int main() {
    XOS::Hooker::TestStartup();
    XOS::Hooker::TestListen();
    XOS::Hooker::TestPhysicalKeys();
    XOS::Hooker::TestMotionCoalescing();
    XOS::Hooker::TestRawMotionOverflow();
    XOS::Hooker::TestOverflow();
    XOS::Hooker::TestStop();
}

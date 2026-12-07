/**
 * @file platform-linux-clipboard-tests.cc
 * @brief Checks clipboard helper isolation and XFixes delivery in a private X server.
 */

#include "../../components/platform/adapter.h"
#include "../../components/platform/backend/impls/linux/commands.h"
#include "../../common/files/temporary-directory.h"
#include "../../common/functional/scope-exit.h"

#include <poll.h>
#include <unistd.h>

#if __has_include(<xcb/xtest.h>)
#include <dlfcn.h>
#include <xcb/xtest.h>
#define NXR_PLATFORM_TEST_HAS_XTEST
#endif

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>

namespace {

using namespace XOS::Platform;
using namespace XOS::Platform::Internal;
using namespace std::chrono_literals;

/**
 * @brief Fails the test with a diagnostic for the behavior under check.
 * @param condition Required test condition.
 * @param message Diagnostic on failure.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Extracts the successful result or reports the platform failure.
 * @param result Platform operation result.
 * @return Owned success value.
 */
template <class Value>
Value Unwrap(Result<Value> result) {
    if (const auto* error = std::get_if<Error>(&result)) {
        throw std::runtime_error(error->message_);
    }
    return std::get<Value>(std::move(result));
}

/**
 * @brief Checks byte preservation, empty clipboard detection and writer capability separation.
 */
void CheckHelpers() {
    auto directory = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(directory), "Could not create clipboard helper fixtures");
    const auto& path            = directory.GetValue().Path();
    const auto  clipboardReader = path / "wl-paste";
    std::ofstream(clipboardReader) << R"(#!/bin/sh
case "$1:$NXR_TEST_CLIPBOARD" in
  --list-types:empty) printf 'Nothing is copied\n' >&2; exit 1 ;;
  --list-types:image) printf 'image/png\n'; exit 0 ;;
  --list-types:partial) printf 'text/plain\n'; exit 0 ;;
  --list-types:text) printf 'text/plain\n'; exit 0 ;;
  *:text) : > "$NXR_TEST_CLIPBOARD_READ"; printf '剪贴板\n\n'; printf 'diagnostic\n' >&2; exit 0 ;;
  *:partial) printf 'partial-payload\n'; exit 1 ;;
  *) exit 1 ;;
esac
)";
    std::filesystem::permissions(clipboardReader, std::filesystem::perms::owner_all);
    // This executable exclusively owns the environment changes made for its child fixtures.
    setenv("PATH", path.c_str(), 1);
    setenv("WAYLAND_DISPLAY", "nxr-clipboard-fixture", 1);
    unsetenv("WAYLAND_SOCKET");
    const auto system     = CreateBackend();
    const auto readMarker = path / "payload-read";

    // The X11 implementations cannot provide global input under a Wayland compositor.
    const auto pointer  = system->SubscribePointerPosition([](const StatusEvent&) {});
    const auto shortcut = system->SubscribeGlobalShortcut({ShortcutKey::A}, [] {});
    const auto input =
        system->SubscribeGlobalInput(GlobalInputDevice::KEYBOARD, [](const auto&) {});
    const auto* pointerError  = std::get_if<Error>(&pointer);
    const auto* shortcutError = std::get_if<Error>(&shortcut);
    const auto* inputError    = std::get_if<Error>(&input);
    Require(
        system->Query(StatusTopic::POINTER, StatusOperation::SUBSCRIBE).availability_ ==
                Availability::UNSUPPORTED &&
            pointerError && pointerError->code_ == ErrorCode::UNSUPPORTED,
        "Wayland must report the unsupported global pointer capability");
    Require(
        system->Query(Capability::GLOBAL_SHORTCUT) == Availability::UNSUPPORTED && shortcutError &&
            shortcutError->code_ == ErrorCode::UNSUPPORTED,
        "Wayland must report the unsupported global shortcut capability");
    Require(
        system->Query(Capability::GLOBAL_INPUT) == Availability::UNSUPPORTED && inputError &&
            inputError->code_ == ErrorCode::UNSUPPORTED,
        "Wayland must report the unsupported global input capability");

    setenv("NXR_TEST_CLIPBOARD_READ", readMarker.c_str(), 1);
    setenv("NXR_TEST_CLIPBOARD", "text", 1);
    Require(
        system->Query(StatusTopic::CLIPBOARD, StatusOperation::READ).availability_ ==
                Availability::AVAILABLE &&
            !std::filesystem::exists(readMarker),
        "A clipboard capability query requested the selection payload");
    Require(
        Unwrap(system->GetClipboardText()) == "剪贴板\n\n",
        "Clipboard output included diagnostics or lost line endings");
    Require(
        system->Query(SystemControl::CLIPBOARD_TEXT) == Availability::UNAVAILABLE,
        "A readable selection exposed a missing clipboard writer as available");
    setenv("NXR_TEST_CLIPBOARD", "empty", 1);
    Require(!Unwrap(system->GetClipboardText()), "An empty selection produced an error");
    setenv("NXR_TEST_CLIPBOARD", "image", 1);
    Require(!Unwrap(system->GetClipboardText()), "A non-text selection produced an error");
    setenv("NXR_TEST_CLIPBOARD", "partial", 1);
    const auto  partial = system->GetClipboardText();
    const auto* error   = std::get_if<Error>(&partial);
    Require(
        error && error->message_.find("partial-payload") == std::string::npos,
        "Failed helper exposed partial clipboard data");

    std::filesystem::rename(clipboardReader, path / "wl-copy");
    Require(
        system->Query(SystemControl::CLIPBOARD_TEXT) == Availability::AVAILABLE,
        "Clipboard writer capability incorrectly requires a clipboard reader");
}

/**
 * @brief Obtains the private Xvfb display number from its readiness pipe.
 * @param fd Owned by the calling Xvfb fixture.
 * @return Local display name in X11 syntax.
 */
std::string ReadDisplay(int fd) {
    const auto  deadline = std::chrono::steady_clock::now() + 5s;
    std::string number;
    while (std::chrono::steady_clock::now() < deadline && number.size() < 12) {
        pollfd pipe{fd, POLLIN, 0};
        if (poll(&pipe, 1, 50) <= 0) {
            continue;
        }
        char digit = '\0';
        if (read(fd, &digit, 1) != 1) {
            break;
        }
        if (digit == '\n' && !number.empty()) {
            return ":" + number;
        }
        if (digit < '0' || digit > '9') {
            break;
        }
        number += digit;
    }
    throw std::runtime_error("Xvfb did not report a private local display");
}

/**
 * @brief Uses Xvfb's readiness pipe to start a private X server.
 * @param display Optional display previously allocated by this same test.
 * @return Open readiness stream and owned process ID.
 */
LinuxCommandStream StartXServer(std::string_view display = {}) {
    std::vector<std::string> arguments{
        "-displayfd", "1", "-screen", "0", "640x480x24", "-nolisten", "tcp", "-noreset"};
    if (!display.empty()) {
        arguments.emplace_back(display);
    }
    return Unwrap(StartLinuxCommandStream("Xvfb", arguments));
}

/**
 * @brief Verifies keyboard, pointer and scroll delivery on a private Xvfb server.
 */
void CheckX11Input() {
#if defined(NXR_PLATFORM_TEST_HAS_XTEST)
    auto                    server = StartXServer();
    const XOS::Common::ScopeExit release([&]() noexcept {
        close(server.fd_);
        StopLinuxCommandStream(server.child_);
    });
    const auto              display = ReadDisplay(server.fd_);
    setenv("DISPLAY", display.c_str(), 1);
    setenv("XDG_SESSION_TYPE", "x11", 1);
    unsetenv("WAYLAND_DISPLAY");
    unsetenv("WAYLAND_SOCKET");
    unsetenv("XAUTHORITY");

    // Test input is sent explicitly to the display allocated for this process.
    const std::unique_ptr<void, decltype(&dlclose)> xcb(dlopen("libxcb.so.1", RTLD_NOW), dlclose);
    const std::unique_ptr<void, decltype(&dlclose)> xtest(
        dlopen("libxcb-xtest.so.0", RTLD_NOW), dlclose);
    Require(xcb && xtest, "XCB and XTEST runtime libraries are required");
    const auto connect = reinterpret_cast<decltype(&xcb_connect)>(dlsym(xcb.get(), "xcb_connect"));
    const auto disconnect =
        reinterpret_cast<decltype(&xcb_disconnect)>(dlsym(xcb.get(), "xcb_disconnect"));
    const auto check =
        reinterpret_cast<decltype(&xcb_request_check)>(dlsym(xcb.get(), "xcb_request_check"));
    const auto send = reinterpret_cast<decltype(&xcb_test_fake_input_checked)>(
        dlsym(xtest.get(), "xcb_test_fake_input_checked"));
    Require(connect && disconnect && check && send, "XTEST symbols are unavailable");
    const std::unique_ptr<xcb_connection_t, decltype(disconnect)> connection(
        connect(display.c_str(), nullptr), disconnect);
    Require(static_cast<bool>(connection), "Could not connect to the private X server");

    const auto platform = CreateBackend();
    Require(
        platform->Query(Capability::GLOBAL_INPUT) == Availability::AVAILABLE, "XInput2 is missing");
    std::mutex                    mutex;
    std::condition_variable       changed;
    std::vector<GlobalInputEvent> events;
    auto                          watch  = Unwrap(platform->SubscribeGlobalInput(
        GlobalInputDevice::KEYBOARD_AND_MOUSE, [&](const GlobalInputEvent& event) {
            std::lock_guard lock(mutex);
            events.push_back(event);
            changed.notify_one();
        }));
    const auto                    inject = [&](std::uint8_t type, std::uint8_t detail) {
        std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(
            check(connection.get(), send(connection.get(), type, detail, 0, XCB_NONE, 20, 21, 0)),
            std::free);
        Require(!error, "The private X server rejected an injected test event");
    };
    inject(XCB_KEY_PRESS, 38);
    inject(XCB_KEY_RELEASE, 38);
    inject(XCB_MOTION_NOTIFY, 0);
    inject(XCB_BUTTON_PRESS, 1);
    inject(XCB_BUTTON_RELEASE, 1);
    inject(XCB_BUTTON_PRESS, 4);
    inject(XCB_BUTTON_RELEASE, 4);
    const auto contains = [&](GlobalInputEventKind kind) {
        return std::ranges::find(events, kind, &GlobalInputEvent::kind_) != events.end();
    };
    {
        std::unique_lock lock(mutex);
        Require(
            changed.wait_for(
                lock,
                4s,
                [&] {
                    return contains(GlobalInputEventKind::KEY_PRESSED) &&
                           contains(GlobalInputEventKind::KEY_RELEASED) &&
                           contains(GlobalInputEventKind::POINTER_MOVED) &&
                           contains(GlobalInputEventKind::MOUSE_BUTTON_PRESSED) &&
                           contains(GlobalInputEventKind::MOUSE_BUTTON_RELEASED) &&
                           contains(GlobalInputEventKind::SCROLLED);
                }),
            "XInput2 omitted an expected desktop event");
        const auto wheel =
            std::ranges::find(events, GlobalInputEventKind::SCROLLED, &GlobalInputEvent::kind_);
        const auto key =
            std::ranges::find(events, GlobalInputEventKind::KEY_PRESSED, &GlobalInputEvent::kind_);
        Require(wheel->scroll_y_ == 1 && key->native_code_ == 38, "XInput2 event fields changed");
    }
    Require(kill(server.child_, SIGTERM) == 0, "Could not stop the isolated X server");
    {
        std::unique_lock lock(mutex);
        Require(
            changed.wait_for(lock, 4s, [&] { return contains(GlobalInputEventKind::SOURCE_LOST); }),
            "XInput2 disconnect was not reported");
    }
    watch.Cancel();
    std::cout << "X11 global keyboard and mouse events passed\n";
#else
    throw std::runtime_error("The XCB XTEST development headers are required");
#endif
}

/**
 * @brief Verifies native same-text and non-text changes without using the caller's X server.
 */
void CheckX11() {
    auto                    server = StartXServer();
    const XOS::Common::ScopeExit release([&]() noexcept {
        close(server.fd_);
        StopLinuxCommandStream(server.child_);
    });
    const auto              display = ReadDisplay(server.fd_);
    setenv("DISPLAY", display.c_str(), 1);
    setenv("XDG_SESSION_TYPE", "x11", 1);
    unsetenv("WAYLAND_DISPLAY");
    unsetenv("WAYLAND_SOCKET");
    unsetenv("XAUTHORITY");
    const auto system   = CreateBackend();
    const auto coverage = system->Query(StatusTopic::CLIPBOARD, StatusOperation::SUBSCRIBE);
    Require(
        coverage.availability_ == Availability::AVAILABLE &&
            coverage.observation_ == ObservationSource::NATIVE,
        "X11 clipboard did not expose XFixes observation");

    std::mutex               mutex;
    std::condition_variable  changed;
    std::vector<StatusEvent> events;
    auto                     watch         = Unwrap(system->SubscribeClipboard(
        [&](const StatusEvent& event) {
            std::lock_guard lock(mutex);
            events.push_back(event);
            changed.notify_all();
        },
        {.interval_ = std::chrono::milliseconds::max()}));
    const auto               waitForNative = [&](std::size_t count) {
        std::unique_lock lock(mutex);
        Require(
            changed.wait_for(lock, 4s, [&] { return events.size() >= count; }),
            "No clipboard event with sampling disabled");
        for (const auto& event : events) {
            Require(
                event.source_ == ObservationSource::NATIVE, "XFixes registration was not active");
        }
    };
    waitForNative(1);
    Unwrap(system->SetClipboardText("same text"));
    waitForNative(2);
    Unwrap(system->SetClipboardText("same text"));
    waitForNative(3);
    Require(
        Unwrap(system->GetClipboardText()) == "same text", "X11 clipboard text did not round-trip");

    auto nonText = std::vector<std::string>{
        "-selection", "clipboard", "-in", "-target", "application/x-nxr-test"};
    Unwrap(RunLinuxClipboardWriter("xclip", nonText, "example"));
    waitForNative(4);
    Unwrap(RunLinuxClipboardWriter("xclip", nonText, "example"));
    waitForNative(5);
    Require(!Unwrap(system->GetClipboardText()), "An X11 non-text selection returned text");
    Unwrap(RunLinuxClipboardWriter(
        "xclip", {"-selection", "clipboard", "-in", "-target", "STRING"}, "caf\xe9"));
    waitForNative(6);
    Require(Unwrap(system->GetClipboardText()) == "café", "X11 STRING did not convert to UTF-8");
    const auto waitForSource = [&](ObservationSource source) {
        std::unique_lock lock(mutex);
        Require(
            changed.wait_for(
                lock,
                9s,
                [&] {
                    return !events.empty() && events.back().source_ == source &&
                           events.back().reason_ == StatusEventReason::SOURCE_CHANGED;
                }),
            "Clipboard source did not change after the X server restarted");
    };
    Require(kill(server.child_, SIGTERM) == 0, "Could not stop the isolated X server");
    waitForSource(ObservationSource::SAMPLED);
    close(server.fd_);
    server.fd_ = -1;
    StopLinuxCommandStream(server.child_);
    server.child_ = -1;
    server        = StartXServer(display);
    Require(ReadDisplay(server.fd_) == display, "X server restart selected a different display");
    waitForSource(ObservationSource::NATIVE);
    Unwrap(system->SetClipboardText("after restart"));
    {
        std::unique_lock lock(mutex);
        Require(
            changed.wait_for(
                lock,
                4s,
                [&] {
                    return events.back().source_ == ObservationSource::NATIVE &&
                           events.back().reason_ == StatusEventReason::CHANGED;
                }),
            "Clipboard changes stopped after X11 reconnection");
    }
    watch.Cancel();
    std::cout << "X11 clipboard notifications passed\n";
}

}  // namespace

/**
 * @brief Runs a local helper test or starts an isolated Xvfb integration test.
 * @param argc Number of arguments.
 * @param argv Optional --x11 or --input-x11 integration selector.
 * @return Zero after all assertions pass.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--x11") {
            CheckX11();
        } else if (argc == 2 && std::string_view(argv[1]) == "--input-x11") {
            CheckX11Input();
        } else {
            CheckHelpers();
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

/**
 * @file platform-linux-input-method-tests.cc
 * @brief Tests Linux input framework discovery and sampling with controlled local helpers.
 */

#include "../../components/platform/adapter.h"

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>

namespace {

using namespace XOS::Platform;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

/**
 * @brief Removes every local helper and data file created by this test.
 */
struct Scratch {
    fs::path directory_;

    /**
     * @brief Removes the private directory after all observers have drained.
     */
    ~Scratch() {
        std::error_code error;
        fs::remove_all(directory_, error);
    }
};

/**
 * @brief Fails with the name of the Linux input provider contract that was violated.
 * @param condition Assertion to verify.
 * @param message Expected behavior.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Creates an executable shell helper on the private PATH.
 * @param path Destination in the scratch directory.
 * @param content Script source using only local shell operations.
 */
void WriteHelper(const fs::path& path, std::string_view content) {
    std::ofstream output(path);
    output << content;
    output.close();
    Require(output.good(), "Could not create the controlled input method helper");
    fs::permissions(path, fs::perms::owner_exec, fs::perm_options::add);
}

/**
 * @brief Updates the selected Fcitx engine without exposing a partial record to the worker.
 * @param state File read by the controlled Fcitx helper.
 * @param id Identity that the helper should return on its next call.
 */
void SetEngine(const fs::path& state, std::string_view id) {
    const auto    next = state.parent_path() / "next";
    std::ofstream output(next);
    output << id << '\n';
    output.close();
    Require(output.good(), "Could not update the controlled Fcitx engine");
    fs::rename(next, state);
}

/**
 * @brief Exercises provider absence, ambiguity, exact identities and sampled callback ordering.
 */
void RunLinuxInputMethodTests() {
    const auto backend     = CreateBackend();
    const auto temp        = std::get<fs::path>(backend->GetDirectory(Directory::TEMPORARY));
    const auto now         = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto privatePath = temp / ("nxr-linux-input-method-" + std::to_string(now));
    Require(fs::create_directory(privatePath), "Could not create the private input method fixture");
    const Scratch fixture{privatePath};
    const auto    state = privatePath / "engine";
    Require(
        setenv("PATH", privatePath.c_str(), 1) == 0 &&
            setenv("NXR_INPUT_METHOD_FIXTURE", state.c_str(), 1) == 0 &&
            unsetenv("GTK_IM_MODULE") == 0 && unsetenv("QT_IM_MODULE") == 0 &&
            unsetenv("XMODIFIERS") == 0,
        "Could not isolate local desktop command lookup");

    const auto tryWatch = backend->SubscribeInputMethod([](const StatusEvent&) {});
    Require(
        std::get<Error>(backend->GetInputMethod()).code_ == ErrorCode::UNSUPPORTED &&
            std::get<Error>(tryWatch).code_ == ErrorCode::UNSUPPORTED,
        "A session with neither helper must report unsupported for reads and subscriptions");

    WriteHelper(privatePath / "ibus", "#!/bin/sh\nprintf 'xkb:us::eng\\n'\n");
    const InputMethodStatus ibus{.id_ = "ibus:xkb:us::eng"};
    Require(
        backend->GetInputMethod() == Result<InputMethodStatus>(ibus),
        "The adapter did not return the complete IBus engine identity");

    SetEngine(state, "pinyin");
    WriteHelper(
        privatePath / "fcitx5-remote",
        "#!/bin/sh\nIFS= read -r engine < \"$NXR_INPUT_METHOD_FIXTURE\"\n"
        "printf '%s\\n' \"$engine\"\n");
    Require(
        std::get<Error>(backend->GetInputMethod()).code_ == ErrorCode::UNAVAILABLE,
        "Two active providers without a session preference must report unavailable");
    Require(setenv("XMODIFIERS", "@im=fcitx", 1) == 0, "Could not set the fixture provider");

    const InputMethodStatus before{.id_ = "fcitx5:pinyin"};
    const InputMethodStatus after{.id_ = "fcitx5:keyboard-us"};
    Require(
        backend->GetInputMethod() == Result<InputMethodStatus>(before),
        "The adapter did not respect the configured Fcitx provider");

    std::mutex               mutex;
    std::condition_variable  ready;
    std::vector<StatusEvent> events;
    auto                     watch  = std::get<StatusSubscription>(backend->SubscribeInputMethod(
        [&](const StatusEvent& event) {
            std::lock_guard lock(mutex);
            events.push_back(event);
            ready.notify_all();
        },
        {.interval_ = 30ms}));
    const auto               expect = [&](std::size_t                               index,
                            const InputMethodStatus&                  current,
                            const std::optional<Result<StatusValue>>& previous) {
        std::unique_lock lock(mutex);
        Require(
            ready.wait_for(lock, 3s, [&] { return events.size() > index; }),
            "The sampled Linux input method callback did not arrive");
        const auto& event = events.at(index);
        Require(
            event.topic_ == StatusTopic::INPUT_METHOD && event.sequence_ == index + 1 &&
                event.source_ == ObservationSource::SAMPLED && event.previous_ == previous &&
                event.current_ == Result<StatusValue>(StatusValue(current)),
            "The sampled Linux event differed from the selected engine");
    };
    expect(0, before, std::nullopt);
    SetEngine(state, "keyboard-us");
    expect(1, after, StatusValue(before));
    Require(watch.CancelAndWait(2s), "The sampled Linux observer failed to drain");
    Require(events.size() == 2, "The sampled Linux observer delivered duplicate callbacks");
}

}  // namespace

/**
 * @brief Runs the Linux fixture in a private process environment.
 * @return Exit status of the input method verification.
 */
int main() {
    try {
        RunLinuxInputMethodTests();
        std::cout << "Linux input method discovery and sampled callbacks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

/**
 * @file platform-file-watch-recovery-tests.cc
 * @brief Verifies filesystem source recovery and cancellation during native cleanup.
 */

#include "../../common/files/temporary-directory.h"
#include "../../components/platform/backend/backend.h"
#include "../../components/platform/backend/files/file-watch-native.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string_view>
#include <utility>

namespace {

namespace fs = std::filesystem;
using namespace XOS::Platform;
using namespace XOS::Platform::Internal;
using namespace std::chrono_literals;

// Keep old wake callbacks available after their provider tokens are released.
using Registration = std::pair<SignalStatus, std::weak_ptr<int>>;
std::atomic<unsigned>      registrations{0};
std::promise<Registration> firstRegistration, secondRegistration;
std::promise<void>         extraRegistration;

// Publish the native source and pause its teardown so the test can observe pending cancellation.
bool                       testCancellation = false;
std::promise<SignalStatus> cancelRegistration;
std::promise<void>         closingRegistration;
std::shared_future<void>   releaseRegistration;

/*
 * The fallback test fails its first native registration and observes the retry separately.
 */
bool               failFirstRegistration = false;
std::promise<void> failedRegistration, recoveredRegistration;

/**
 * @brief Simulates a native token whose stop callback signals and whose cleanup takes time.
 */
class CancelRegistration final {
public:

    /**
     * @brief Installs a stop callback before exposing the native source to the test.
     * @param signal Wake callback supplied by the filesystem worker.
     * @param stop Cancellation token from the filesystem worker.
     */
    CancelRegistration(const SignalStatus& signal, std::stop_token stop)
        : stop_(stop, [signal] { signal(StatusSignal::SOURCE_LOST); }) {
    }

    /**
     * @brief Holds cleanup open until the test has checked the cancellation deadline.
     */
    ~CancelRegistration() {
        closingRegistration.set_value();
        (void)releaseRegistration.wait_for(6s);
    }

private:

    // Stop callbacks run synchronously and exercise the native wake path during cancellation.
    std::stop_callback<std::function<void()>> stop_;
};

/**
 * @brief Exposes the common file watcher using the provider defined below.
 */
struct TestBackend final : Backend {
    /**
     * @brief Constructs the file watcher fixture backend.
     */
    TestBackend() = default;
};

/**
 * @brief Reports a failed recovery assertion.
 * @param condition Required condition.
 * @param message Diagnostic for a false condition.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Replaces a watched file's parent and delivers an old source-loss event afterward.
 */
void CheckRetiredSource() {
    auto temporary = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(temporary), "Could not create the private watch directory");
    const auto root   = temporary.GetValue().Path();
    const auto parent = root / "parent";
    const auto file   = parent / "file";
    fs::create_directory(parent);

    const TestBackend  backend;
    std::promise<void> created;
    auto               received    = created.get_future();
    auto               original    = firstRegistration.get_future();
    auto               replacement = secondRegistration.get_future();
    auto               unexpected  = extraRegistration.get_future();
    auto               watch       = std::get<FileWatchSubscription>(backend.WatchFiles(
        file,
        [&](const FileEvent& event) {
            if (event.kind_ == FileEventKind::CREATED && event.path_ == file) {
                created.set_value();
            }
        },
        {.interval_ = std::chrono::milliseconds::max()}));
    Require(original.wait_for(3s) == std::future_status::ready, "Missing initial native watch");
    const auto [stale, oldToken] = original.get();

    fs::rename(parent, root / "old-parent");
    fs::create_directory(parent);
    stale(StatusSignal::SOURCE_LOST);
    Require(replacement.wait_for(3s) == std::future_status::ready, "Missing rebound native watch");
    const auto [current, newToken] = replacement.get();
    Require(oldToken.expired(), "The old native registration did not close");

    stale(StatusSignal::SOURCE_LOST);
    Require(
        unexpected.wait_for(2s) == std::future_status::timeout,
        "An old callback cancelled the new watch");
    Require(!newToken.expired(), "The rebound native watch was retired prematurely");
    std::ofstream(file) << "created";
    current(StatusSignal::REFRESH);
    Require(
        received.wait_for(3s) == std::future_status::ready,
        "The new watch did not report creation");
    watch.Cancel();
    Require(newToken.expired(), "Cancellation did not release the rebound native watch");
}

/**
 * @brief Checks reentrant cancellation and an external wait while native cleanup is pending.
 */
void CheckCancellationDrain() {
    auto temporary = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(temporary), "Could not create the private watch directory");
    const auto file = temporary.GetValue().Path() / "file";

    const TestBackend                    backend;
    std::promise<bool>                   cancelFromCallback;
    std::promise<void>                   release;
    auto                                 registered      = cancelRegistration.get_future();
    auto                                 closing         = closingRegistration.get_future();
    auto                                 cancelled       = cancelFromCallback.get_future();
    auto                                 capture         = std::make_shared<int>(1);
    const std::weak_ptr<int>             captureReleased = capture;
    std::optional<FileWatchSubscription> watch;
    releaseRegistration = release.get_future().share();

    // The fixture releases its first wake only after the callback can see its owning handle.
    watch.emplace(
        std::get<FileWatchSubscription>(backend.WatchFiles(
            file,
            [&, capture = std::move(capture)](const FileEvent& event) {
                if (event.kind_ == FileEventKind::CREATED && event.path_ == file) {
                    (void)capture;
                    cancelFromCallback.set_value(watch->CancelAndWait(3s));
                }
            },
            {.interval_ = std::chrono::milliseconds::max()})));
    Require(registered.wait_for(3s) == std::future_status::ready, "Missing native watch");
    auto wake = registered.get();
    std::ofstream(file) << "created";
    wake(StatusSignal::REFRESH);

    Require(cancelled.wait_for(2s) == std::future_status::ready, "Reentrant cancellation blocked");
    Require(!cancelled.get(), "The callback reported cleanup while it was still running");
    Require(closing.wait_for(2s) == std::future_status::ready, "Native cleanup did not start");
    Require(!watch->CancelAndWait(25ms), "Cancellation completed before native cleanup");
    Require(!watch->CancelAndWait(0ms), "An immediate check reported pending cleanup as complete");
    Require(!captureReleased.expired(), "Callback capture was released before native cleanup");

    release.set_value();
    Require(watch->CancelAndWait(3s), "Cancellation did not complete after native cleanup");
    Require(captureReleased.expired(), "The callback capture survived a completed drain");
    auto completed = std::move(*watch);
    Require(watch->CancelAndWait(0ms), "The moved-from watch should have no work to drain");
    Require(completed.CancelAndWait(0ms), "A completed watch should stay drained after a move");
}

/**
 * @brief Verifies that a failed native allocation preserves sampling and later registration.
 */
void CheckSetupRecovery() {
    auto temporary = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(temporary), "Could not create the private watch directory");
    const auto         file = temporary.GetValue().Path() / "sampled";
    const TestBackend  backend;
    std::promise<void> created;
    auto               delivered = created.get_future();
    auto               failed    = failedRegistration.get_future();
    auto               recovered = recoveredRegistration.get_future();
    auto               watch     = std::get<FileWatchSubscription>(backend.WatchFiles(
        file,
        [&](const FileEvent& event) {
            if (event.kind_ == FileEventKind::CREATED && event.path_ == file) {
                created.set_value();
            }
        },
        {.interval_ = 25ms}));
    Require(failed.wait_for(3s) == std::future_status::ready, "The failing provider was not used");
    std::ofstream(file) << "sampled";
    Require(
        delivered.wait_for(3s) == std::future_status::ready, "Sampling stopped after setup failed");
    Require(
        recovered.wait_for(8s) == std::future_status::ready, "Native registration never recovered");
    Require(watch.CancelAndWait(3s), "The recovered watch did not drain");
}

}  // namespace

/**
 * @brief Supplies controllable native registrations to the common filesystem worker.
 * @param directory Directory passed to the simulated provider.
 * @param recursive Whether the worker requested recursive native observation.
 * @param maxEntries Traversal limit passed to the simulated provider.
 * @param signal Wake callback associated with this registration.
 * @param stop Cancellation token for the native provider.
 * @return Native token released by the worker when it rebinds or stops.
 */
std::shared_ptr<void> XOS::Platform::Internal::ObserveFileChanges(
    [[maybe_unused]] const fs::path& directory,
    [[maybe_unused]] bool            recursive,
    [[maybe_unused]] std::size_t     maxEntries,
    SignalStatus                     signal,
    std::stop_token                  stop) {
    if (failFirstRegistration) {
        if (++registrations == 1) {
            failedRegistration.set_value();
            throw std::bad_alloc();
        }
        recoveredRegistration.set_value();
        return std::make_shared<int>(1);
    }
    if (testCancellation) {
        auto token = std::make_shared<CancelRegistration>(signal, stop);
        cancelRegistration.set_value(std::move(signal));
        return token;
    }
    auto token = std::make_shared<int>(1);
    switch (++registrations) {
    case 1:  firstRegistration.set_value({std::move(signal), token}); break;
    case 2:  secondRegistration.set_value({std::move(signal), token}); break;
    case 3:  extraRegistration.set_value(); break;
    default: break;
    }
    return token;
}

/**
 * @brief Runs a deterministic filesystem lifecycle regression.
 * @param argc Number of command line arguments.
 * @param argv Command line arguments and optional test name.
 * @return Zero when the selected regression passes.
 */
int main(int argc, char* argv[]) {
    try {
        testCancellation      = argc == 2 && std::string_view(argv[1]) == "--cancel-drain";
        failFirstRegistration = argc == 2 && std::string_view(argv[1]) == "--setup-recovery";
        if (failFirstRegistration) {
            CheckSetupRecovery();
        } else if (testCancellation) {
            CheckCancellationDrain();
        } else {
            CheckRetiredSource();
        }
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}

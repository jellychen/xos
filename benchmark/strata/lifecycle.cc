/**
 * @file lifecycle.cc
 * @brief Race shutdown against long-running users without mounting a real host directory.
 */

#include "backend.h"

#include <components/strata/fs/dev-cxx.h>
#include <components/strata/fs/lease.h>
#include <components/strata/platform/mount.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <random>
#include <thread>

namespace {

using namespace XOS::Strata;
using Dev::Status;

/**
 * @brief Reject the first detach, then count only successful, registered requests.
 * @param session Test registration with a borrowed counter.
 * @param target Target supplied by the test.
 * @return Zero after a valid retry, otherwise minus one with errno.
 */
int Detach(Platform::Session& session, const std::string& target) {
    if (!session.driver_ || target != session.target_) {
        errno = EINVAL;
        return -1;
    }
    auto& count = *static_cast<int*>(session.driver_);
    if (++count == 1) {
        errno = EBUSY;
        return -1;
    }
    return 0;
}

/**
 * @brief Deliver early cancellation before a driver appears, including failed startup.
 * @param publish True to publish a busy test driver, false to finish without registration.
 * @return True if cancellation, rejection, retry and reuse all preserve ownership.
 */
bool Cancel(bool publish) {
    using Platform::MountState;
    Platform::Session session;
    if (session.Stop("/one", Detach) == 0 || errno != ENOENT || !session.Begin() ||
        session.Begin() || session.State() != MountState::STARTING) {
        return false;
    }
    int         result = 0, error = 0, count = 0;
    std::thread controller([&] {
        result = session.Stop("/one", Detach);
        error  = errno;
    });

    /*
     * Wait for the actual request, with a bound so a regression cannot hang CI.
     */
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (session.State() != MountState::STOPPING && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    const bool waiting = session.State() == MountState::STOPPING;
    if (publish && waiting) {
        std::lock_guard lock(session.mutex_);
        session.target_ = "/one";
        session.Publish(&count, Platform::MountBackend::FSKIT);
    } else {
        session.Finish();
    }
    controller.join();
    if (!waiting) {
        return false;
    }

    if (publish) {
        if (result >= 0 || error != EBUSY || session.State() != MountState::MOUNTED ||
            session.Backend() != Platform::MountBackend::FSKIT ||
            session.Stop("/one", Detach) < 0 || session.Stop("/one", Detach) < 0 ||
            session.State() != MountState::STOPPING || count != 2) {
            return false;
        }
        session.Finish();
    } else if (result || count) {
        return false;
    }
    if (session.Backend() != Platform::MountBackend::NONE || session.State() != MountState::IDLE ||
        !session.Begin() || session.State() != MountState::STARTING) {
        return false;
    }
    session.Finish();
    return true;
}

/**
 * @brief Verify both public entry points and cleanup after rejection or failure.
 * @param file Private backing file.
 * @return True if admission is exclusive and the failed driver leaves the volume usable.
 */
bool Admission(const std::filesystem::path& file) {
    Dev::Workspace         workspace;
    Platform::MountSession session(workspace, "");
    Platform::MountSession other(workspace.Native(), std::string("x\0y", 3));
    if (session.Mount() != Status::NOT_OPEN ||
        workspace.Open(file, TestOptions()) != Status::SUCCESS) {
        return false;
    }

    {
        Detail::Lease lease;
        if (lease.Acquire(workspace.Native()) < 0 || session.Mount() != Status::BUSY ||
            other.Mount() != Status::BUSY || workspace.RequestShutdown() != Status::BUSY ||
            workspace.Native().Mkdir("/live") < 0 || workspace.Flush() != Status::SUCCESS) {
            return false;
        }
    }

    const auto capabilities = Platform::Capabilities();
    const auto expected = capabilities.directory_ || capabilities.drive_ ? Status::INVALID_ARGUMENT
                                                                         : Status::UNSUPPORTED;
    Version    info;
    return session.Mount() == expected && other.Mount() == expected &&
           workspace.Native().Stat("/live", info) == 0 && workspace.Shutdown() == Status::SUCCESS &&
           session.Mount() == Status::NOT_OPEN;
}

/**
 * @brief Allow exactly one of shutdown or acquisition to win each race.
 * @param file Previously closed volume.
 * @return True when the loser gets the corresponding typed error and shutdown completes.
 */
bool Race(const std::filesystem::path& file) {
    Volume volume;
    if (volume.Attach(file, TestOptions()) < 0) {
        return false;
    }
    std::atomic<bool> start{false}, done{false};
    bool              acquired = false;
    int               failure  = 0;
    std::thread       user([&] {
        Detail::Lease lease;
        start.wait(false, std::memory_order_acquire);
        acquired = lease.Acquire(volume) == 0;
        failure  = errno;
        done.wait(false, std::memory_order_acquire);
    });

    start.store(true, std::memory_order_release);
    start.notify_one();
    const bool closing = volume.RequestShutdown() == 0;
    const auto error   = errno;
    done.store(true, std::memory_order_release);
    done.notify_one();
    user.join();

    return acquired != closing && (acquired ? error == EBUSY : failure == EBADF) &&
           volume.Shutdown() == 0 && volume.CanExit();
}

}

/**
 * @brief Check the lifecycle with either the native driver or the unsupported build.
 * @return Zero on success.
 */
int main() {
    std::error_code error;
    const auto      dir = std::filesystem::temp_directory_path(error) /
                          ("strata-lifecycle-" + std::to_string(std::random_device{}()));
    if (error || !std::filesystem::create_directory(dir, error)) {
        return 1;
    }
    const auto file = dir / "work.strata";
    bool       ok   = Cancel(false) && Cancel(true) && Admission(file);
    for (int i = 0; i < 64 && ok; ++i) {
        ok = Race(file);
    }
    if (!ok) {
        std::fprintf(stderr, "Volume lifetime check failed, errno %d\n", errno);
    }
    std::filesystem::remove_all(dir, error);
    return ok && !error ? 0 : 1;
}

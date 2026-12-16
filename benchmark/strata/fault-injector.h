/**
 * @file fault-injector.h
 * @brief Child-only instrumentation of the private test volume and its journal.
 */

#ifndef STRATA_BENCHMARK_FAULT_INJECTOR_H
#define STRATA_BENCHMARK_FAULT_INJECTOR_H

#include "../../components/strata/fs/database/storage.h"

#include <array>
#include <atomic>
#include <cstdlib>
#include <thread>

#include <signal.h>
#include <unistd.h>

namespace XOS::Strata::Detail {

/**
 * @brief Each notification fits one atomic pipe write independent of volume recovery.
 */
struct FaultNotice {
    /**
     * @brief Monotonic boundary number and the caller's current operation.
     */
    int ordinal_ = 0;
    int event_   = 0;

    /**
     * @brief Identify the actual worker and journal calls, independent of the requested test.
     */
    int worker_  = 0;
    int journal_ = 0;
};

#ifdef STRATA_FAULT_SITES
/**
 * @brief Separate the replay scheduling policy from the guard and worker key.
 */
inline constexpr int kSiteStride = 1 << 20;
/**
 * @brief Begin tracing the armed operation in the instrumented child only.
 * @param pipe Child notification channel.
 * @param target Guard and thread role, or zero for census.
 */
void ArmSites(int pipe, int target);

/**
 * @brief Stop accepting guard events before the final acknowledgement.
 */
void DisarmSites();
#endif

/**
 * @brief Hold a selected writer at its I/O boundary for an external SIGKILL.
 */
class FaultInjector {
public:

    /**
     * @brief These event names also define the on-pipe identifiers.
     */
    static constexpr std::array names_{
        "armed",
        "completed",
        "before-write",
        "after-write",
        "before-sync",
        "after-sync",
        "before-truncate",
        "after-truncate",
        "before-read",
        "after-read",
        "application",
        "code-site"};

    /**
     * @brief Install hooks before opening the test file or starting any worker.
     * @param pipe Descriptor inherited exclusively from the controller.
     * @param target Positive boundary, zero for calibration, negative for asynchronous termination.
     * @param reads Include native reads in the interruptible events.
     */
    void Install(int pipe, int target, bool reads) {
        pipe_     = pipe;
        target_   = target;
        reads_    = reads;
        owner_    = std::this_thread::get_id();
        auto* vfs = StrataVfs();
        if (!vfs || !vfs->xOpen) {
            std::_Exit(90);
        }
        injector_  = this;
        open_      = vfs->xOpen;
        vfs->xOpen = Observe;
    }

    /**
     * @brief Begin counting only after the scenario has reached its intended phase.
     */
    void Arm() {
        Notify(0, 0, false);
#ifdef STRATA_FAULT_SITES
        ArmSites(pipe_, target_);
#else
        active_.store(true, std::memory_order_release);
#endif
    }

    /**
     * @brief Mark a point in a compound operation before its final commit.
     */
    void Application() {
        Step(10, nullptr);
    }

    /**
     * @brief Publish successful completion so the verifier can require the new state.
     */
    [[noreturn]] void Complete() {
#ifdef STRATA_FAULT_SITES
        DisarmSites();
#endif
        active_.store(false, std::memory_order_release);
        Notify(1, counter_.load(std::memory_order_relaxed), false);
        if (!target_) {
            std::_Exit(0);
        }
        Stop();
    }

private:

    /**
     * @brief The native method tables outlive all calls in the isolated child process.
     */
    static inline FaultInjector* injector_ = nullptr;
    decltype(sqlite3_vfs::xOpen) open_     = nullptr;
    const sqlite3_io_methods*    native_[2]{};
    sqlite3_io_methods           hooks_[2]{};

    /**
     * @brief The writer and maintenance worker share one total order of candidate events.
     */
    std::atomic<bool> active_{false};
    std::atomic<int>  counter_{0};
    std::thread::id   owner_;
    int               pipe_ = -1, target_ = 0;
    bool              reads_ = false;

    /**
     * @brief Keep the target alive until the controller confirms a real signal death.
     */
    [[noreturn]] static void Stop() {
        /*
         * The controller can send SIGKILL as soon as it reads the notification.
         * Raising SIGSTOP concurrently can strand waitpid on macOS. Keep the
         * selected call blocked without racing another process-wide signal.
         */
        for (;;) {
            pause();
        }
    }

    /**
     * @brief Publish one self-contained completion or boundary notification.
     * @param event Index in the event table.
     * @param ordinal Current sequence number.
     * @param journal True for the native rollback journal.
     */
    void Notify(int event, int ordinal, bool journal) const {
        const FaultNotice notice{ordinal, event, std::this_thread::get_id() != owner_, journal};
        if (write(pipe_, &notice, sizeof(notice)) != sizeof(notice)) {
            std::_Exit(92);
        }
    }

    /**
     * @brief Count events before and after each eligible native I/O.
     * @param event Event name index.
     * @param file Active file or null for application events.
     */
    void Step(int event, sqlite3_file* file) {
        if (!active_.load(std::memory_order_acquire)) {
            return;
        }
        const auto next = counter_.fetch_add(1, std::memory_order_relaxed) + 1;
        if (next == target_) {
            Notify(event, next, file && file->pMethods == &hooks_[1]);
            Stop();
        }
    }

    /**
     * @brief Resolve the original table using only the borrowed handle identity.
     * @param file Open test file or journal.
     * @return Native SQLite implementation for that handle.
     */
    const sqlite3_io_methods* Native(sqlite3_file* file) const {
        return native_[file->pMethods == &hooks_[1]];
    }

    /**
     * @brief Forward every native request once without altering the result or byte count.
     * @param vfs Private native file system.
     * @param name Volume or journal path.
     * @param file Native handle being allocated.
     * @param flags SQLite open flags.
     * @param actual Effective access flags.
     * @return Original SQLite status.
     */
    static int
    Observe(sqlite3_vfs* vfs, const char* name, sqlite3_file* file, int flags, int* actual) {
        auto&     probe  = *injector_;
        const int status = probe.open_(vfs, name, file, flags, actual);
        if (status || !(flags & (SQLITE_OPEN_MAIN_DB | SQLITE_OPEN_MAIN_JOURNAL))) {
            return status;
        }
        const int index      = (flags & SQLITE_OPEN_MAIN_JOURNAL) != 0;
        probe.native_[index] = file->pMethods;
        auto& hooks          = probe.hooks_[index];
        hooks                = *file->pMethods;
        hooks.xWrite =
            [](sqlite3_file* stream, const void* input, int count, sqlite3_int64 offset) {
                injector_->Step(2, stream);
                const int result = injector_->Native(stream)->xWrite(stream, input, count, offset);
                injector_->Step(3, stream);
                return result;
            };
        hooks.xSync = [](sqlite3_file* stream, int flags) {
            injector_->Step(4, stream);
            const int result = injector_->Native(stream)->xSync(stream, flags);
            injector_->Step(5, stream);
            return result;
        };
        hooks.xTruncate = [](sqlite3_file* stream, sqlite3_int64 size) {
            injector_->Step(6, stream);
            const int result = injector_->Native(stream)->xTruncate(stream, size);
            injector_->Step(7, stream);
            return result;
        };
        if (probe.reads_) {
            hooks.xRead = [](sqlite3_file* stream, void* output, int count, sqlite3_int64 offset) {
                injector_->Step(8, stream);
                const int result = injector_->Native(stream)->xRead(stream, output, count, offset);
                injector_->Step(9, stream);
                return result;
            };
        }
        file->pMethods = &hooks;
        return status;
    }
};

}

#endif

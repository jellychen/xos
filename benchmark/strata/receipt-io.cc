/**
 * @file receipt-io.cc
 * @brief Pause the isolated test writer at a specific native file operation.
 */

#include "receipt-io.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unistd.h>

namespace {

/**
 * @brief Immutable forwarding table shared by handles with identical methods and file roles.
 */
struct Methods {
    /**
     * @brief First member so a SQLite file can recover its registered method table.
     */
    sqlite3_io_methods copy_{};

    /**
     * @brief Original immutable table borrowed from the host VFS.
     */
    const sqlite3_io_methods* native_ = nullptr;

    /**
     * @brief Main file, rollback journal or write-ahead log.
     */
    const char* role_ = nullptr;
};

/**
 * @brief One isolated test process owns the registered tables until SIGKILL or exit.
 */
std::array<Methods, 16>      tables{};
std::mutex                   registration;
decltype(sqlite3_vfs::xOpen) originalOpen = nullptr;

/**
 * @brief Eight counts in read, write, sync, truncate order, before then after each call.
 */
std::array<std::atomic<int>, 8> hits{};
std::atomic<bool>               enabled{false};
std::mutex                      reporting;
int                             selected = -1, ordinal = 0;

/**
 * @brief Block the selected call until the controller kills this writer.
 * @param stream Open, instrumented file.
 * @param point Index of a before or after boundary.
 * @param input Borrowed bytes for a write, otherwise null.
 * @param size Requested write size in bytes.
 * @param offset Requested write offset.
 * @return Original methods for a normal call.
 */
const sqlite3_io_methods* Observe(
    sqlite3_file* stream,
    int           point,
    const void*   input  = nullptr,
    int           size   = 0,
    sqlite3_int64 offset = 0) {
    const auto& methods = *reinterpret_cast<const Methods*>(stream->pMethods);
    if (enabled.load(std::memory_order_acquire)) {
        const auto    n          = hits[point].fetch_add(1, std::memory_order_relaxed) + 1;
        constexpr int kTornWrite = 8;
        const bool    torn       = point == 2 && selected == kTornWrite && size > 1;
        if ((point == selected || torn) && n == ordinal) {
            /*
             * Keep a worker cut alive through process death. The main thread
             * must never return a trace and exit after a worker announces a cut.
             */
            std::lock_guard lock(reporting);
            if (!enabled.load(std::memory_order_acquire)) {
                return methods.native_;
            }
            /*
             * A torn write persists only its first half in a private test volume.
             * The caller never observes a false successful write or continues.
             */
            if (torn && methods.native_->xWrite(stream, input, size / 2, offset) != SQLITE_OK) {
                std::_Exit(92);
            }
            std::printf("cut %d %d %s\n", selected, n, methods.role_);
            std::fflush(stdout);
            for (;;) {
                pause();
            }
        }
    }
    return methods.native_;
}

/**
 * @brief Forward the open and instrument data, rollback journal and WAL handles only.
 * @param vfs Borrowed native VFS.
 * @param name Host file name.
 * @param file Caller-provided handle.
 * @param flags Requested open flags.
 * @param actual Optional effective flags.
 * @return Unmodified result of the native open.
 */
int Open(sqlite3_vfs* vfs, const char* name, sqlite3_file* file, int flags, int* actual) {
    const int status = originalOpen(vfs, name, file, flags, actual);
    if (status != SQLITE_OK ||
        !(flags & (SQLITE_OPEN_MAIN_DB | SQLITE_OPEN_MAIN_JOURNAL | SQLITE_OPEN_WAL))) {
        return status;
    }

    /*
     * Publish a fully initialized table once. Independent SQLite connections can
     * open the same role concurrently without mutating another handle's callbacks.
     */
    const char*     role = flags & SQLITE_OPEN_WAL            ? "wal"
                           : flags & SQLITE_OPEN_MAIN_JOURNAL ? "journal"
                                                              : "main";
    std::lock_guard lock(registration);
    for (auto& slot : tables) {
        if (slot.native_) {
            if (slot.native_ == file->pMethods && slot.role_ == role) {
                file->pMethods = &slot.copy_;
                return status;
            }
            continue;
        }
        slot.native_ = file->pMethods;
        slot.role_   = role;
        auto& copy   = slot.copy_;
        copy         = *slot.native_;
        copy.xRead   = [](sqlite3_file* stream, void* bytes, int size, sqlite3_int64 offset) {
            const int result = Observe(stream, 0)->xRead(stream, bytes, size, offset);
            Observe(stream, 1);
            return result;
        };
        copy.xWrite = [](sqlite3_file* stream, const void* bytes, int size, sqlite3_int64 offset) {
            const int result =
                Observe(stream, 2, bytes, size, offset)->xWrite(stream, bytes, size, offset);
            Observe(stream, 3);
            return result;
        };
        copy.xSync = [](sqlite3_file* stream, int mode) {
            const int result = Observe(stream, 4)->xSync(stream, mode);
            Observe(stream, 5);
            return result;
        };
        copy.xTruncate = [](sqlite3_file* stream, sqlite3_int64 size) {
            const int result = Observe(stream, 6)->xTruncate(stream, size);
            Observe(stream, 7);
            return result;
        };
        file->pMethods = &copy;
        return status;
    }
    std::_Exit(90);
}

}

/**
 * @brief Install instrumentation only in a disposable writer before initialization.
 * @param vfs Native SQLite-compatible VFS supplied by the tested engine.
 */
extern "C" void ReceiptInstall(sqlite3_vfs* vfs) {
    const auto* point = std::getenv("STRATA_RECEIPT_POINT");
    if (!vfs || !vfs->xOpen || !point || std::sscanf(point, "%d,%d", &selected, &ordinal) != 2) {
        std::_Exit(91);
    }
    originalOpen = vfs->xOpen;
    vfs->xOpen   = Open;
}

/**
 * @brief Start observing after the confirmed reference images are visible.
 */
extern "C" void ReceiptArm() {
    enabled.store(true, std::memory_order_release);
}

/**
 * @brief Publish actual counts so an absent operation never counts as a tested fault.
 */
extern "C" void ReceiptReport() {
    std::lock_guard lock(reporting);
    enabled.store(false, std::memory_order_release);
    std::printf("trace");
    for (const auto& count : hits) {
        std::printf(" %d", count.load(std::memory_order_relaxed));
    }
    std::putchar('\n');
    std::fflush(stdout);
}

/**
 * @file directory-threads.cc
 * @brief Tests shared directory position and caller-owned buffers across native threads.
 */

#include "rename-parity.h"
#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/unistd.h"
#include "kernel/text.h"

namespace {

/**
 * @brief One reader borrows its own output buffer until joined.
 */
struct Reader {
    /**
     * @brief Shared directory owned by the main thread.
     */
    DIR* stream_;

    /**
     * @brief Private result used for comparison after the join.
     */
    dirent record_;

    /**
     * @brief Only the first worker replaces the published file.
     */
    bool writer_;
};

/**
 * @brief Reads exactly one entry and leaves the result in the caller's buffer.
 * @param argument Reader retained by the main thread.
 * @return Original argument on success or null on failure.
 */
void* ReadOne(void* argument) noexcept {
    auto&   reader = *static_cast<Reader*>(argument);
    dirent* result = nullptr;

    /*
     * A process-wide directory change must leave the open stream intact.
     */
    if (chdir("/bin") || !XOS::MiniOS::Benchmark::ObserveReplacement(reader.writer_)) {
        return nullptr;
    }
    errno = EBUSY;
    if (readdir_r(reader.stream_, &reader.record_, &result) || result != &reader.record_ ||
        errno != EBUSY) {
        return nullptr;
    }
    return argument;
}

}  // namespace

/**
 * @brief Compares the first distinct system entries with unordered concurrent reads.
 * @param stream Fresh stream opened by the caller on the system directory.
 * @return Zero on success or the failed stage number.
 */
extern "C" int CheckDirectoryThreads(DIR* stream) noexcept {
    /*
     * A failed copy must not consume the first record.
     */
    dirent* result = nullptr;
    if (!stream || readdir_r(stream, reinterpret_cast<dirent*>(1), &result) != EFAULT || result ||
        telldir(stream)) {
        return 85;
    }

    /*
     * Reserve enough guarded stack slots for every reader on small targets.
     */
#if defined(MINIOS_FOREGROUND_USER)
    constexpr unsigned kReaders = 4;
#else
    constexpr unsigned kReaders = 8;
#endif
    ino_t expected[kReaders]{};
    for (auto& inode : expected) {
        const auto* record = readdir(stream);
        if (!record || !record->d_ino) {
            return 86;
        }
        inode = record->d_ino;
    }
    const long after = telldir(stream);
    rewinddir(stream);
    if (chdir("/") || !XOS::MiniOS::Benchmark::PrepareReplacement()) {
        return 86;
    }

    Reader    readers[kReaders]{};
    pthread_t threads[kReaders]{};
    unsigned  started = 0;
    for (; started < kReaders; ++started) {
        readers[started].stream_ = stream;
        readers[started].writer_ = started == 0;
        if (pthread_create(&threads[started], nullptr, ReadOne, &readers[started])) {
            break;
        }
    }

    /*
     * Drain all launched threads even if another launch or read failed.
     */
    bool success = started == kReaders;
    for (unsigned i = 0; i < started; ++i) {
        void* value = nullptr;
        if (pthread_join(threads[i], &value) || value != &readers[i]) {
            success = false;
            continue;
        }

        for (auto& inode : expected) {
            if (inode == readers[i].record_.d_ino) {
                inode = 0;
                break;
            }
        }
    }
    for (const auto inode : expected) {
        if (inode) {
            return 87;
        }
    }
    char path[5]{};
    if (getcwd(path, sizeof(path)) != path || !XOS::MiniOS::Detail::MatchesText(path, "/bin") ||
        chdir("..")) {
        return 88;
    }
    return success && XOS::MiniOS::Benchmark::FinishReplacement() && after > 0 &&
                   telldir(stream) == after
               ? 0
               : 88;
}

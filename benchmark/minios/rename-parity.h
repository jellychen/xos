/**
 * @file rename-parity.h
 * @brief Shared namespace visibility probe for concurrent native readers and a writer.
 */

#ifndef MINIOS_BENCHMARK_RENAME_PARITY_H
#define MINIOS_BENCHMARK_RENAME_PARITY_H

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/sched.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/stat.h"
#include "user/include/unistd.h"

namespace XOS::MiniOS::Benchmark {

/**
 * @brief Creates two distinguishable objects before worker stacks consume free frames.
 * @return True when the published file and replacement have distinct lengths.
 */
[[nodiscard]] inline bool PrepareReplacement() noexcept {
    const int current = open("/publish-data", O_CREAT | O_EXCL | O_WRONLY, 0600);
    const int next    = open("/publish-next", O_CREAT | O_EXCL | O_WRONLY, 0600);
    return current >= 0 && next >= 0 && write(current, "a", 1) == 1 && write(next, "bc", 2) == 2 &&
           !close(current) && !close(next);
}

/**
 * @brief Checks that lookups always see an intact file across publication.
 * @param writer True for the single participant responsible for replacement.
 * @return True when every lookup succeeds and each reader observes monotone lengths.
 */
[[nodiscard]] inline bool ObserveReplacement(bool writer) noexcept {
    /*
     * Preserve a private tokenizer across yields to other active readers.
     */
    char  input[] = "first:second";
    char* cursor  = nullptr;
    if (strtok_r(input, ":", &cursor) != input || strcmp(input, "first")) {
        return false;
    }
    off_t length = 1;
    for (unsigned round = 0; round < 8; ++round) {
        if (writer && round == 4 && rename("/publish-next", "/publish-data")) {
            return false;
        }
        const int saved = errno;
        if (writer) {
            errno = 0;
        }
        const auto number = strtol(writer ? "92233720368547758080" : "42", nullptr, 10);
        if (number != (writer ? __LONG_MAX__ : 42) || sched_yield() ||
            errno != (writer ? ERANGE : saved)) {
            return false;
        }

        if (writer) {
            errno = saved;
        }

        struct stat info{};
        if (stat("/publish-data", &info) || info.st_size < length || info.st_size > 2 ||
            info.st_nlink != 1 || sched_yield()) {
            return false;
        }
        length = info.st_size;
    }
    return (!writer || length == 2) && strtok_r(nullptr, ":", &cursor) == input + 6 &&
           !strcmp(input + 6, "second") && !strtok_r(nullptr, ":", &cursor);
}

/**
 * @brief Confirms final contents and removes the published name after all joins.
 * @return True if the target owns the new bytes and the old source name is absent.
 */
[[nodiscard]] inline bool FinishReplacement() noexcept {
    char        bytes[2]{};
    struct stat info{};
    const int   fd = open("/publish-data", O_RDONLY);
    return fd >= 0 && read(fd, bytes, sizeof(bytes)) == 2 && bytes[0] == 'b' && bytes[1] == 'c' &&
           !close(fd) && stat("/publish-next", &info) == -1 && errno == ENOENT &&
           !unlink("/publish-data");
}

}  // namespace XOS::MiniOS::Benchmark

#endif

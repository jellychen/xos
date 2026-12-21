/**
 * @file thread-bank.cc
 * @brief Verifies distinct frame identities, fallback and copy-on-write under high RAM pressure.
 */

#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace {

constexpr size_t kWords = 4096 / sizeof(uint64_t);
constexpr size_t kPages = 5120;

/**
 * @brief Touches more than the sparse test bank and checks both ends of every page.
 * @param seed Iteration-specific pattern, different after every unmap.
 */
void Exercise(uint64_t seed) noexcept {
    constexpr size_t bytes  = kPages * 4096;
    auto*            memory = static_cast<uint64_t*>(
        mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (memory == MAP_FAILED) {
        _exit(110);
    }
    for (size_t i = 0; i < kPages; ++i) {
        volatile auto* page = memory + i * kWords;
        if (page[0] || page[kWords - 1]) {
            _exit(111);
        }
        page[0]          = seed + i;
        page[kWords - 1] = ~(seed + i);
    }
    const auto child = fork();
    if (!child) {
        for (size_t i = 0; i < kPages; i += 7) {
            volatile auto* page = memory + i * kWords;
            if (page[0] != seed + i || page[kWords - 1] != ~(seed + i)) {
                _exit(112);
            }
            page[0] = i;
            if (page[0] != i) {
                _exit(113);
            }
        }
        _exit(0);
    }
    int status = -1;
    if (child < 0 || waitpid(child, &status, 0) != child || status) {
        _exit(114);
    }
    for (size_t i = kPages; i-- > 0;) {
        volatile auto* page = memory + i * kWords;
        if (page[0] != seed + i || page[kWords - 1] != ~(seed + i)) {
            _exit(115);
        }
    }
    if (munmap(memory, bytes)) {
        _exit(116);
    }
}

}  // namespace

/**
 * @brief Times two checked passes, excluding serial delivery from the measurement.
 */
extern "C" [[noreturn]] void _start() noexcept {
    timespec start{};
    timespec stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(117);
    }
    Exercise(0xabcdef0000000000ull);
    Exercise(0x1234560000000000ull);
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(118);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed <= 0) {
        _exit(119);
    }
    char text[] = "bank 0000000000000000\n";
    for (unsigned i = 0; i < 16; ++i) {
        text[5 + i] = "0123456789abcdef"[(elapsed >> (60 - 4 * i)) & 15];
    }
    _exit(write(1, text, sizeof(text) - 1) == sizeof(text) - 1 ? 63 : 120);
}

/**
 * @file thread-timing.h
 * @brief Reports the mean time of one checked cycle without timing console I/O.
 */

#ifndef MINIOS_BENCHMARK_THREAD_TIMING_H
#define MINIOS_BENCHMARK_THREAD_TIMING_H

#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace {

/**
 * @brief Executes 32 cycles using the native monotonic clock.
 * @param label Program name consumed by the topology runner.
 * @param cycle Checked workload that exits immediately on a failed invariant.
 */
template <size_t Size>
void MeasureCycles(const char (&label)[Size], void (*cycle)() noexcept) noexcept {
    timespec start{}, stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(240);
    }
    for (unsigned i = 0; i < 32; ++i) {
        cycle();
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(241);
    }

    /*
     * Restrict the arithmetic after subtraction to a single native word.
     * Leave eight hexadecimal digits between the label and the newline.
     */
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 32 || elapsed > UINT32_MAX) {
        _exit(242);
    }
    const auto average = static_cast<unsigned>(elapsed) / 32;
    char       text[Size + 9];
    for (size_t i = 0; i < Size - 1; ++i) {
        text[i] = label[i];
    }
    text[Size - 1] = ' ';
    for (unsigned i = 0; i < 8; ++i) {
        text[Size + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    text[Size + 8] = '\n';
    if (write(1, text, sizeof(text)) != sizeof(text)) {
        _exit(243);
    }
}

}  // namespace

#endif

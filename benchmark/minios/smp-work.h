/**
 * @file smp-work.h
 * @brief Identical atomic coverage, yielding and computation across native ABIs.
 */

#ifndef MINIOS_BENCHMARK_SMP_WORK_H
#define MINIOS_BENCHMARK_SMP_WORK_H

/*
 * Compose the affine transform by squaring, independent of the timed recurrence.
 */
static inline unsigned Expected(unsigned seed, unsigned iterations) {
    unsigned scale = 1664525u;
    unsigned bias  = 1013904223u;
    for (unsigned steps = 8 * iterations; steps; steps >>= 1) {
        if (steps & 1) {
            seed = seed * scale + bias;
        }
        bias *= scale + 1;
        scale *= scale;
    }
    return seed;
}

/**
 * @brief Execute eight compute slices and publish each observed CPU.
 */
static inline unsigned RunSlices(
    unsigned  value,
    unsigned  iterations,
    unsigned* seen,
    unsigned (*current)(void),
    int (*yield_cpu)(void)) {
    for (unsigned pass = 0; pass < 8; ++pass) {
        const unsigned cpu = current();
        if (cpu >= 8) {
            return 0;
        }
        __atomic_fetch_or(seen, 1u << cpu, __ATOMIC_RELAXED);
        for (unsigned i = 0; i < iterations; ++i) {
            value = value * 1664525u + 1013904223u;
        }
        if (yield_cpu()) {
            return 0;
        }
    }
    return value;
}

#endif

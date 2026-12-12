/**
 * @file quickjs-gc.js
 * @brief Compare automatic cycle collection and explicit full collections in the QuickJS CLI.
 */
"use strict";

/**
 * @brief Measure allocation while keeping a verified set of old-to-young references alive.
 * @param count Number of objects retained across automatic collections.
 * @return Milliseconds per phase, including twelve full collections in the last phase.
 */
function MeasureCollections(count) {
    const roots = Array.from({length: count}, (_, i) => ({i, next: null}));
    gc();

    // Retain a sample of the new cycles from old objects while the rest become unreachable.
    const start = performance.now();
    for (let i = 0; i < 1000000; ++i) {
        const item = {i, next: null};
        item.next = item;
        if (i % 5000 === 0) {
            roots[i % count].next = item;
        }
    }
    const cycles = performance.now();
    for (let i = 0; i < count; i += 5000) {
        const item = roots[i].next;
        if (item.next !== item || item.i % count !== i) {
            throw new Error("lost a live cross-generation reference");
        }
    }

    // With no cycle the previous assignment can be reclaimed by reference counting.
    const beginShort = performance.now();
    for (let i = 0; i < 1000000; ++i) {
        roots[0].next = {i, next: null};
    }
    const short = performance.now();
    for (let i = 0; i < 12; ++i) {
        gc();
    }
    const full = performance.now();
    if (roots[0].next.i !== 999999) {
        throw new Error("lost the last short-lived object");
    }
    return {cycles: cycles - start, short: short - beginShort, full: full - short};
}

const timings = MeasureCollections(Number(scriptArgs[1] || 60000));
gc();
print(JSON.stringify(timings));

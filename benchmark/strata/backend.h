/**
 * @file backend.h
 * @brief Test-only format selector shared by verified benchmarks and child writers.
 */

#ifndef STRATA_BENCHMARK_BACKEND_H
#define STRATA_BENCHMARK_BACKEND_H

#include "../../components/strata/fs/options.h"

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace XOS::Strata {

/**
 * @brief Request benchmarks with the shipping configuration, including background timers.
 * @return True when the caller requested the public defaults.
 */
[[nodiscard]] inline bool TestDefaults() {
    const char* name = std::getenv("STRATA_TEST_BACKEND");
    return name && (std::string_view(name) == "default" || std::string_view(name) == "default-wal");
}

/**
 * @brief Select the same explicit backend for each fresh open and restart in a test process.
 * @return SQLite, buffered LOG or LOG with recoverable per-request WAL records.
 */
[[nodiscard]] inline Options TestOptions() {
    Options     options;
    const char* name = std::getenv("STRATA_TEST_BACKEND");
    if (const char* legacy = std::getenv("STRATA_TEST_LEGACY")) {
        options.packed_log_ = std::string_view(legacy) != "1";
    }
    if (TestDefaults()) {
        options.log_wal_ = std::string_view(name) == "default-wal";
        return options;
    }
    if (name && std::string_view(name) == "sqlite") {
        options.metadata_backend_ = MetadataBackend::SQLITE;
    } else if (name) {
        options.log_wal_ = std::string_view(name) == "wal";
        if (!options.log_wal_ && std::string_view(name) != "log") {
            std::fputs(
                "STRATA_TEST_BACKEND must be default, default-wal, sqlite, log or wal.\n", stderr);
            std::abort();
        }
        options.metadata_backend_ = MetadataBackend::LOG;

        /*
         * Reuse the same LOG volume format at different memory ceilings.
         */
        if (const char* limit = std::getenv("STRATA_TEST_METADATA_MIB")) {
            char* end = nullptr;
            auto  mib = std::strtol(limit, &end, 10);
            if (*end || mib < 64 || mib > 128) {
                std::fputs("STRATA_TEST_METADATA_MIB must be 64 through 128.\n", stderr);
                std::abort();
            }
            options.metadata_memory_bytes_ = mib * (1LL << 20);
        }
    }
    if (!SupportsBackend(options.metadata_backend_)) {
        std::fputs("The requested Strata test backend was excluded at build time.\n", stderr);
        std::exit(1);
    }
    return options;
}

}

#endif

/**
 * @file export-benchmark.cc
 * @brief Measures repeated export enumeration, snapshot access and symbol lookup.
 */

#include "components/dll/library.h"

#include <chrono>
#include <iostream>

/**
 * @brief Measure the warm enumeration, snapshot and symbol lookup paths.
 * @param argc Argument count including the program name.
 * @param argv Library path and an exported symbol name.
 * @return Zero if all operations succeeded throughout the measurement.
 */
int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: dll_export_bench <library> <symbol>\n";
        return 1;
    }
    auto opened = XOS::Dll::Library::Load(argv[1]);
    if (!opened) {
        std::cerr << opened.GetError().message_ << '\n';
        return 1;
    }
    const auto& library = opened.GetValue();
    const auto  first   = library.EnumerateExports();
    if (!first) {
        std::cerr << first.GetError().message_ << '\n';
        return 1;
    }

    using Clock = std::chrono::steady_clock;
    // Repeated operations amortize startup and clock overhead.
    constexpr int kEnumerationRuns = 4000;
    constexpr int kLookupRuns      = 1000000;
    std::size_t   count            = 0;
    auto          start            = Clock::now();
    for (int i = 0; i < kEnumerationRuns; ++i) {
        const auto exports = library.EnumerateExports();
        if (!exports) {
            std::cerr << exports.GetError().message_ << '\n';
            return 1;
        }
        count += exports.GetValue().size();
    }
    const auto enumerationTime = std::chrono::duration<double, std::nano>(Clock::now() - start);

    const std::string_view name(argv[2]);
    start = Clock::now();
    for (int i = 0; i < kLookupRuns; ++i) {
        const auto address = library.GetAddress(name);
        if (!address || !address.GetValue()) {
            std::cerr << "Benchmark symbol lookup failed\n";
            return 1;
        }
    }
    const auto lookupTime = std::chrono::duration<double, std::nano>(Clock::now() - start);

    start = Clock::now();
    for (int i = 0; i < kLookupRuns; ++i) {
        const auto exports = library.GetExportSnapshot();
        if (!exports || exports.GetValue()->size() != first.GetValue().size()) {
            std::cerr << "Benchmark export snapshot failed\n";
            return 1;
        }
    }
    const auto snapshotTime = std::chrono::duration<double, std::nano>(Clock::now() - start);

    std::cout << count / kEnumerationRuns << " exports\n"
              << "EnumerateExports " << enumerationTime.count() / kEnumerationRuns << " ns/op\n"
              << "GetExportSnapshot " << snapshotTime.count() / kLookupRuns << " ns/op\n"
              << "GetAddress " << lookupTime.count() / kLookupRuns << " ns/op\n";
    return 0;
}

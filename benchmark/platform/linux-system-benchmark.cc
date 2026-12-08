/**
 * @file linux-system-benchmark.cc
 * @brief Measures native Linux process inventory and system-helper completion latency.
 */

#include "../../components/platform/adapter.h"
#include "../../components/platform/backend/impls/linux/commands.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {

using namespace XOS::Platform;
using Clock = std::chrono::steady_clock;

/**
 * @brief Measures median and 95th-percentile latency after a small warmup.
 * @param name Label printed with the timing results.
 * @param operation Successful system operation to run in each sample.
 */
void Measure(const char* name, auto operation) {
    std::array<double, 100> times;
    for (int warmup = 0; warmup < 5; ++warmup) {
        operation();
    }
    for (auto& time : times) {
        const auto started = Clock::now();
        operation();
        time = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
    }
    std::ranges::sort(times);
    const double median = (times[49] + times[50]) / 2;
    std::cout << name << " median " << median << " ms, P95 " << times[94] << " ms\n";
}

/**
 * @brief Counts the currently visible processes and rejects a failed snapshot.
 * @param backend Backend being measured.
 * @return Size of the visible process inventory.
 * @throws std::runtime_error When the backend cannot collect the snapshot.
 */
std::size_t CountProcesses(const Backend& backend) {
    const auto result = backend.GetProcesses();
    if (const auto* error = std::get_if<Error>(&result)) {
        throw std::runtime_error(error->message_);
    }
    return std::get<std::vector<ProcessInfo>>(result).size();
}

}  // namespace

/**
 * @brief Runs repeatable Linux system measurements without changing system settings.
 * @return Zero when all measured operations succeed.
 */
int main() {
    try {
        const auto backend = CreateBackend();
        std::cout << "Visible processes " << CountProcesses(*backend) << '\n';
        Measure("Process inventory", [&] { (void)CountProcesses(*backend); });
        Measure("Helper completion after EOF", [] {
            // Closing the pipe before exiting isolates the wait for the child after its output
            // ends.
            const auto result =
                Internal::RunLinuxCommand("/bin/sh", {"-c", "exec >&- 2>&-; /bin/sleep 0.003"});
            if (const auto* error = std::get_if<Error>(&result)) {
                throw std::runtime_error(error->message_);
            }
        });
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

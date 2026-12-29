/**
 * @file performance.cc
 * @brief Measures native dispatch, intrusive references and shared service lookups.
 */

#include "counter-object.h"
#include "reordered-counter.h"
#include "components/xcom/registry.h"

#include <chrono>
#include <cstdio>

namespace XOS::Xcom::Test {

namespace {

/**
 * @brief Fixed sample size for each reported operation.
 */
constexpr std::size_t kIterations = 1'000'000;

/**
 * @brief Measure a hot operation and retain its result as an observable checksum.
 * @tparam Operation Type of the workload function.
 * @param name Description printed with the measurement.
 * @param operation Operation to time.
 */
template <class Operation>
void Measure(const char* name, const Operation& operation) {
    const auto start    = std::chrono::steady_clock::now();
    uint64_t   checksum = 0;
    for (std::size_t sample = 0; sample < kIterations; ++sample) {
        checksum += operation();
    }
    const auto elapsed     = std::chrono::steady_clock::now() - start;
    const auto nanoseconds = std::chrono::duration<double, std::nano>(elapsed).count();
    std::printf(
        "%-24s %9.2f ns/op  (%llu)\n",
        name,
        nanoseconds / static_cast<double>(kIterations),
        static_cast<unsigned long long>(checksum));
}

/**
 * @brief Benchmark one statically registered or dynamically loaded counter.
 * @param registry Registry containing the counter module.
 * @return True if the test service is available.
 */
[[nodiscard]] bool MeasureRegistry(Registry& registry) {
    XComPtr<Counter> counter;
    if (registry.GetService(kCounterAliases[0], counter) != XCOM_OK) {
        return false;
    }
    static_cast<void>(counter->Add(1));
    const auto& raw   = counter.Borrow();
    const auto* table = reinterpret_cast<const Counter::VTable*>(raw.ops_);
    Measure("C ABI call", [&] { return table->read_(raw.object_); });
    Measure("XComPtr arrow call", [&] { return counter->Read(); });
    /*
     * Complete adaptation before timing the steady-state method call.
     */
    const auto reordered = counter.As<ReorderedCounter>();
    if (!reordered || reordered->Read() != counter->Read()) {
        return false;
    }
    Measure("Reordered arrow call", [&] { return reordered->Read(); });
    Measure("XComPtr copy/release", [&] {
        const auto copy = counter;
        return copy->Read();
    });
    const AtomicXComPtr published(counter);
    Measure("AtomicXComPtr load", [&] {
        const auto held = published.Load();
        return held->Read();
    });
    Measure("QueryInterface/release", [&] {
        const auto reader = counter.As<CounterReader>();
        return reader.Call<&CounterReader::VTable::read_>();
    });
    Measure("Cached GetService", [&] {
        XComPtr<Counter> service;
        return registry.GetService(kCounterAliases[0], service) == XCOM_OK ? service->Read() : 0;
    });
    Measure("GetService by CID", [&] {
        const auto service = registry.GetService<Counter>(kCounterClass);
        return service ? service->Read() : 0;
    });
    Measure("CreateInstance by CID", [&] {
        const auto instance = registry.CreateInstance<Counter>(kCounterClass);
        return instance ? instance->Add(1) : 0;
    });
    return true;
}

}  // namespace

}  // namespace XOS::Xcom::Test

/**
 * @brief Run the microbenchmark with either fixture registration path.
 * @param argc Number of arguments.
 * @param argv Fixture library path, when supplied.
 * @return Zero after successfully measuring the counter.
 */
#if defined(_WIN32) && !defined(__CYGWIN__)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    using namespace XOS::Xcom;
    using namespace XOS::Xcom::Test;

    Registry   registry;
    Id         module{};
    const auto status = argc == 2 ? registry.LoadModule(argv[1], module)
                                  : registry.RegisterModule(kCounterDescriptor);
    if (status != XCOM_OK) {
        std::fprintf(stderr, "Fixture registration failed (%d)\n", static_cast<int>(status));
        return 1;
    }
    return MeasureRegistry(registry) ? 0 : 1;
}

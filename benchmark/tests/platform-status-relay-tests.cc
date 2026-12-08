/**
 * @file platform-status-relay-tests.cc
 * @brief Tests status relay isolation and measures notification dispatch overhead.
 */

#include "../../components/platform/backend/native-observation.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using namespace XOS::Platform;
using namespace XOS::Platform::Internal;

/**
 * @brief Verifies that exceptions, reentry and concurrent registration preserve delivery.
 * @return True when all expected listeners see the intended notifications.
 */
bool CheckRelay() {
    std::shared_ptr<void> replacement;
    unsigned              delivered  = 0;
    unsigned              otherTopic = 0;
    unsigned              replaced   = 0;
    const auto            other =
        ListenForStatusSignals(StatusTopic::CLOCK, [&](StatusSignal) { ++otherTopic; });
    const auto throwing = ListenForStatusSignals(StatusTopic::POWER, [](StatusSignal) {
        throw std::runtime_error("injected wake failure");
    });
    auto       existing = ListenForStatusSignals(StatusTopic::POWER, [&](StatusSignal signal) {
        if (signal == StatusSignal::REFRESH) {
            ++delivered;
        }
        if (!replacement) {
            replacement =
                ListenForStatusSignals(StatusTopic::POWER, [&](StatusSignal) { ++replaced; });
        }
    });
    PublishStatusSignal(StatusTopic::POWER);
    if (delivered != 1 || replaced != 0 || otherTopic != 0) {
        return false;
    }
    existing.reset();
    PublishStatusSignal(StatusTopic::POWER);
    if (delivered != 1 || replaced != 1 || otherTopic != 0) {
        return false;
    }

    constexpr unsigned    kIterations = 4000;
    std::atomic<unsigned> total{0};
    const auto            stable = ListenForStatusSignals(
        StatusTopic::USB, [&](StatusSignal) { total.fetch_add(1, std::memory_order_relaxed); });
    std::jthread registrar([&] {
        for (unsigned i = 0; i < kIterations; ++i) {
            const auto transient = ListenForStatusSignals(StatusTopic::USB, [](StatusSignal) {});
        }
    });
    const auto   publish = [&] {
        for (unsigned i = 0; i < kIterations; ++i) {
            PublishStatusSignal(StatusTopic::USB);
        }
    };
    std::jthread first(publish);
    std::jthread second(publish);
    first.join();
    second.join();
    registrar.join();
    return total == 2 * kIterations;
}

/**
 * @brief Measures the median cost of dispatch to one active topic.
 * @param additionalTopics Whether to register listeners for unrelated topics.
 * @return Median nanoseconds per notification from seven independent runs.
 */
double MeasureRelay(bool additionalTopics) {
    constexpr unsigned kIterations = 300000;
    unsigned           callbacks   = 0;
    const auto         target =
        ListenForStatusSignals(StatusTopic::POWER, [&](StatusSignal) { ++callbacks; });
    std::vector<std::shared_ptr<void>> inactive;
    if (additionalTopics) {
        for (unsigned i = 0; i <= static_cast<unsigned>(StatusTopic::INPUT_METHOD); ++i) {
            const auto topic = static_cast<StatusTopic>(i);
            if (topic != StatusTopic::POWER) {
                inactive.push_back(ListenForStatusSignals(topic, [](StatusSignal) {}));
            }
        }
    }
    std::array<double, 7> samples{};
    for (auto& sample : samples) {
        const auto start = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < kIterations; ++i) {
            PublishStatusSignal(StatusTopic::POWER);
        }
        sample = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start)
                     .count() /
                 kIterations;
    }
    if (callbacks != kIterations * samples.size()) {
        throw std::runtime_error("unexpected number of benchmark callbacks");
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
}

}  // namespace

/**
 * @brief Runs the relay regression or its opt-in microbenchmark.
 * @param argc Number of command line arguments.
 * @param argv Arguments including the optional benchmark selector.
 * @return Zero when the requested check succeeds.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark") {
        std::cout << "one topic " << MeasureRelay(false) << " ns/notification\n"
                  << "sixteen topics " << MeasureRelay(true) << " ns/notification\n";
        return 0;
    }
    if (!CheckRelay()) {
        std::cerr << "Status notification delivery violated the relay contract\n";
        return 1;
    }
    return 0;
}

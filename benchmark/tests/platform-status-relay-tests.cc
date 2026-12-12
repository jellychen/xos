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
 * @brief Verifies publication order across a batch, cancellation and reuse of an idle topic.
 * @return True if only the surviving listeners receive the next notification in order.
 */
bool CheckBatch() {
    constexpr unsigned                 kCount = 4096;
    std::vector<unsigned>              received;
    std::vector<std::shared_ptr<void>> listeners;
    for (unsigned i = 0; i < kCount; ++i) {
        listeners.push_back(ListenForStatusSignals(
            StatusTopic::DISPLAY, [&, i](StatusSignal) { received.push_back(i); }));
        if (i % 2 == 0) {
            listeners.back().reset();
        }
    }
    PublishStatusSignal(StatusTopic::DISPLAY);
    if (received.size() != kCount / 2) {
        return false;
    }
    for (unsigned i = 0; i < received.size(); ++i) {
        if (received[i] != 2 * i + 1) {
            return false;
        }
    }
    listeners.clear();
    PublishStatusSignal(StatusTopic::DISPLAY);
    auto last = ListenForStatusSignals(
        StatusTopic::DISPLAY, [&](StatusSignal) { received.push_back(kCount); });
    PublishStatusSignal(StatusTopic::DISPLAY);
    return received.size() == kCount / 2 + 1 && received.back() == kCount;
}

/**
 * @brief Measures registration of a batch before its first native notification.
 * @return Median microseconds for 4096 registrations across seven batches.
 */
double MeasureRegistration() {
    constexpr unsigned    kCount = 4096;
    std::array<double, 7> samples{};
    for (auto& sample : samples) {
        std::vector<std::shared_ptr<void>> listeners;
        listeners.reserve(kCount);
        const auto start = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < kCount; ++i) {
            listeners.push_back(ListenForStatusSignals(StatusTopic::DISPLAY, [](StatusSignal) {}));
        }
        sample = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start)
                     .count();
        listeners.clear();
        PublishStatusSignal(StatusTopic::DISPLAY);
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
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
                  << "sixteen topics " << MeasureRelay(true) << " ns/notification\n"
                  << "4096 registrations " << MeasureRegistration() << " us/batch\n";
        return 0;
    }
    if (!CheckRelay() || !CheckBatch()) {
        std::cerr << "Status notification delivery violated the relay contract\n";
        return 1;
    }
    return 0;
}

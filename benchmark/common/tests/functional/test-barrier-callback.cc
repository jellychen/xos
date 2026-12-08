/**
 * @file test-barrier-callback.cc
 * @brief Tests thread-safe aggregation and completion of asynchronous arrivals.
 */

#include "../../../../common/functional/barrier-callback.h"
#include "../../../../common/functional/barrier-closure.h"
#include "../../../../common/functional/scope-exit.h"
#include "../../../../common/diagnostics/check.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief A result accepted by copy and able to fail a requested insertion.
 */
struct CopyOnlyResult {
    /**
     * @brief Create a copy source.
     * @param value Value retained in the result.
     * @param copyBudget Number of allowed copy generations, or -1 for no limit.
     */
    explicit CopyOnlyResult(int value, int copyBudget = -1)
        : value_(value), copy_budget_(copyBudget) {
    }

    /**
     * @brief Copy from a result unless it is marked as failing.
     * @param other Value to copy.
     * @throws std::runtime_error If the source requests a failed insertion.
     */
    CopyOnlyResult(const CopyOnlyResult& other)
        : value_(other.value_),
          copy_budget_(other.copy_budget_ > 0 ? other.copy_budget_ - 1 : other.copy_budget_) {
        if (other.copy_budget_ == 0) {
            throw std::runtime_error("barrier input copy failed");
        }
    }

    /**
     * @brief Ensure an insertion cannot construct this result by moving.
     * @param other Value that could otherwise be moved.
     */
    CopyOnlyResult(CopyOnlyResult&& other) = delete;

    // Stored value and remaining allowed copy generations.
    int value_;
    int copy_budget_;
};

/**
 * @brief Check immediate completion, caller selection and release of unfinished captures.
 */
void CheckCompletionLifetime() {
    const auto owner        = std::this_thread::get_id();
    int        calls        = 0;
    const auto empty        = BarrierClosure(0, OnceCallback<void()>([&] {
                                          CHECK(std::this_thread::get_id() == owner);
                                          ++calls;
                                      }));
    const auto emptyResults = BarrierCallback<int>(
        0, RepeatingCallback<void(const std::vector<int>&)>([&](const std::vector<int>& results) {
            CHECK(results.empty() && std::this_thread::get_id() == owner);
            ++calls;
        }));
    CHECK(empty && emptyResults && calls == 2);

    auto                     resource = std::make_shared<int>(6);
    const std::weak_ptr<int> observed = resource;
    const auto               arrivals =
        BarrierClosure(2, OnceCallback<void()>([&, retained = std::move(resource)] {
                           CHECK(std::this_thread::get_id() != owner);
                           calls += *retained;
                       }));
    arrivals.Run();
    CHECK(calls == 2 && !observed.expired());
    std::thread final([arrivals] { arrivals.Run(); });
    final.join();
    CHECK(calls == 8 && observed.expired());

    auto                     abandoned = std::make_shared<int>(5);
    const std::weak_ptr<int> dropped   = abandoned;
    {
        const auto unused = BarrierCallback<int>(
            1,
            OnceCallback<void(std::vector<int>)>(
                [retained = std::move(abandoned)](std::vector<int>) { CHECK(*retained == 0); }));
        CHECK(unused && !dropped.expired());
    }
    CHECK(dropped.expired());
}

/**
 * @brief Deliver both concurrent barriers once and publish each participant's result.
 */
void CheckConcurrentArrivals() {
    constexpr std::size_t     kWorkers = 8;
    std::array<int, kWorkers> writes{};
    const auto                caller = std::this_thread::get_id();
    std::atomic<unsigned>     count{0};
    const auto                closure =
        BarrierClosure(kWorkers, OnceCallback<void()>([&] {
                           CHECK(caller != std::this_thread::get_id());
                           CHECK(std::accumulate(writes.begin(), writes.end(), 0) == 36);
                           count.fetch_add(1, std::memory_order_relaxed);
                       }));
    using Values       = std::vector<std::unique_ptr<int>>;
    const auto results = BarrierCallback<std::unique_ptr<int>>(
        kWorkers, OnceCallback<void(Values)>([&](Values values) {
            CHECK(values.size() == kWorkers && caller != std::this_thread::get_id());
            unsigned received = 0;
            for (const auto& value : values) {
                received |= 1U << *value;
            }
            CHECK(received == (1U << kWorkers) - 1);
            count.fetch_add(1, std::memory_order_relaxed);
        }));

    {
        std::array<std::thread, kWorkers> workers;
        ScopeExit                         joinWorkers([&workers]() noexcept {
            for (auto& worker : workers) {
                if (worker.joinable()) {
                    worker.join();
                }
            }
        });
        for (std::size_t index = 0; index < workers.size(); ++index) {
            workers[index] = std::thread([&, index, closure, results] {
                writes[index] = static_cast<int>(index + 1);
                closure.Run();
                results.Run(std::make_unique<int>(static_cast<int>(index)));
            });
        }
    }
    CHECK(count.load(std::memory_order_relaxed) == 2);
}

/**
 * @brief Move mutable references and preserve capacity after a throwing copy.
 */
void CheckResultOwnershipAndFailure() {
    int value       = 0;
    using Values    = std::vector<std::unique_ptr<int>>;
    const auto move = BarrierCallback<std::unique_ptr<int>&>(
        1, OnceCallback<void(Values)>([&](Values values) { value = *values.front(); }));
    auto input = std::make_unique<int>(17);
    move.Run(input);
    CHECK(value == 17 && !input);

    using Copies    = std::vector<CopyOnlyResult>;
    const auto copy = BarrierCallback<const CopyOnlyResult&>(
        1, OnceCallback<void(const Copies&)>([&](const Copies& values) {
            CHECK(values.size() == 1);
            value = values.front().value_;
        }));
    for (const int budget : {0, 1}) {
        try {
            // Fail the initial insertion first, then fail the final vector construction.
            copy.Run(CopyOnlyResult(90, budget));
            CHECK(false);
        } catch (const std::runtime_error&) {
            CHECK(value == 17);
        }
    }
    const CopyOnlyResult good(29);
    copy.Run(good);
    CHECK(value == 29 && good.value_ == 29);
}

}  // namespace

/**
 * @brief Invoke the rejected arrival of an already-completed empty barrier.
 * @param closure Use the argument-free barrier when true.
 * @details Runs in a subprocess because an arrival after completion terminates the process.
 */
void RunEmptyBarrierFailure(bool closure) {
    if (closure) {
        BarrierClosure(0, OnceCallback<void()>([] {})).Run();
        return;
    }
    BarrierCallback<int>(0, OnceCallback<void(std::vector<int>)>([](std::vector<int>) {})).Run(1);
}

/**
 * @brief Run closure and typed barrier regressions.
 */
void TestBarrierCallback() {
    CheckCompletionLifetime();
    CheckConcurrentArrivals();
    CheckResultOwnershipAndFailure();
}

}  // namespace XOS::Common::Tests

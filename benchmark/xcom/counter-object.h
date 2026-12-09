/**
 * @file counter-object.h
 * @brief Supplies the same component implementation for static and loaded modules.
 */

#ifndef XOS_BENCHMARK_XCOM_COUNTER_OBJECT_H
#define XOS_BENCHMARK_XCOM_COUNTER_OBJECT_H

#include "counter-reader-table.h"
#include "components/xcom/xcom.h"

#include <atomic>

namespace XOS::Xcom::Test {

/**
 * @brief Concrete test object with two views and a thread-safe counter.
 */
class CounterObject final : public Implements<CounterObject, Counter, CounterReader> {
public:

    /**
     * @brief Class UUID of the fixture counter.
     */
    static constexpr Id cid_ = MakeId("36cd1802-57e0-45dd-a05d-da7f1e2a46b4");

    /**
     * @brief Initialize the counter and count live instances for lifetime checks.
     * @param initial Starting value.
     */
    explicit CounterObject(uint32_t initial = 0) noexcept : value_(initial) {
        live_.fetch_add(1, std::memory_order_relaxed);
    }

    /**
     * @brief Record each final release.
     */
    ~CounterObject() {
        live_.fetch_sub(1, std::memory_order_relaxed);
    }

    /**
     * @brief Atomically add an increment.
     * @param amount Unsigned increment, with modulo-2^32 arithmetic.
     * @return Counter value following this increment.
     */
    [[nodiscard]] uint32_t Add(uint32_t amount) noexcept {
        return value_.fetch_add(amount, std::memory_order_relaxed) + amount;
    }

    /**
     * @brief Read the current counter.
     * @return Current atomic counter value.
     */
    [[nodiscard]] uint32_t Read() const noexcept {
        return value_.load(std::memory_order_relaxed);
    }

    /**
     * @brief Number of live objects in the current image.
     */
    static inline std::atomic<uint32_t> live_{0};

private:

    /**
     * @brief Value shared by the counter's two interfaces.
     */
    std::atomic<uint32_t> value_{0};
};

/**
 * @brief Class UUID of the fixture counter.
 */
inline constexpr Id kCounterClass = GetCid<CounterObject>();

/**
 * @brief Module UUID of the fixture.
 */
inline constexpr Id kCounterModule = MakeId("d56e0c79-af31-4913-8de1-25c509156a09");

/**
 * @brief Two names resolving to the same registered class.
 */
inline constexpr const char* kCounterAliases[]{"@xos.test/counter;1", "@xos.test/counter-alias;1"};

/**
 * @brief Compile-time descriptor using the counter's generated factory.
 */
inline constexpr XcomClass kCounterClasses[]{MakeClass<CounterObject>(kCounterAliases)};

/**
 * @brief Descriptor shared by the static and dynamic test paths.
 */
inline constexpr XcomModule kCounterDescriptor = MakeModule(kCounterModule, kCounterClasses);

}  // namespace XOS::Xcom::Test

#endif  // XOS_BENCHMARK_XCOM_COUNTER_OBJECT_H

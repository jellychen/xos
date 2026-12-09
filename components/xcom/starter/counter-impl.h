/**
 * @file counter-impl.h
 * @brief Implements the starter counter as an ordinary C++ class.
 */

#ifndef XCOM_STARTER_COUNTER_IMPL_H
#define XCOM_STARTER_COUNTER_IMPL_H

#include <cstdint>

namespace XcomStarter {

/**
 * @brief Owns the mutable value of a counter.
 */
class CounterImpl final {
public:

    /**
     * @brief Construct a counter with a caller-supplied initial value.
     * @param initial Starting value.
     */
    explicit CounterImpl(std::uint32_t initial = 0) noexcept : value_(initial) {
    }

    /**
     * @brief Add an amount to this instance's value.
     * @param amount Unsigned increment.
     * @return Updated counter value modulo 2^32.
     */
    [[nodiscard]] std::uint32_t Add(std::uint32_t amount) noexcept {
        value_ += amount;
        return value_;
    }

private:

    /**
     * @brief Counter value protected by the adapter when exported through XCOM.
     */
    std::uint32_t value_;
};

}  // namespace XcomStarter

#endif  // XCOM_STARTER_COUNTER_IMPL_H

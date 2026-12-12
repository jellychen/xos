/**
 * @file plain-counter.h
 * @brief Supplies a conventional final class with no XCOM dependency.
 */

#ifndef XOS_BENCHMARK_XCOM_PLAIN_COUNTER_H
#define XOS_BENCHMARK_XCOM_PLAIN_COUNTER_H

#include <cstdint>
#include <memory>
#include <stdexcept>

namespace XOS::Xcom::Test {

/**
 * @brief Ordinary C++ counter used both directly and through an XCOM component.
 */
class PlainCounter final {
public:

    /**
     * @brief Construct a zero counter for registry activation.
     */
    PlainCounter() noexcept = default;

    /**
     * @brief Construct from ordinary move-only state.
     * @param initial Optional owned starting value.
     */
    explicit PlainCounter(std::unique_ptr<std::uint32_t> initial) noexcept
        : value_(initial ? *initial : 0) {
    }

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    /**
     * @brief Exercise an implementation constructor that rejects its arguments.
     * @param failure Message to propagate to the C++ caller.
     * @throws std::invalid_argument For the supplied test input.
     */
    explicit PlainCounter(const char* failure) {
        throw std::invalid_argument(failure);
    }
#endif

    /**
     * @brief Add to the current value.
     * @param amount Increment with unsigned wraparound.
     * @return Updated value.
     */
    [[nodiscard]] std::uint32_t Add(std::uint32_t amount) noexcept {
        value_ += amount;
        return value_;
    }

    /**
     * @brief Provide a C++ overload alongside the method exported through the ABI.
     * @return Incremented value.
     */
    [[nodiscard]] std::uint32_t Add() noexcept {
        return Add(1);
    }

    /**
     * @brief Read the current counter.
     * @return Stored value.
     */
    [[nodiscard]] std::uint32_t Read() const noexcept {
        return value_;
    }

private:

    /**
     * @brief Plain state, which the exported adapter serializes per instance.
     */
    std::uint32_t value_ = 0;
};

}  // namespace XOS::Xcom::Test

#endif  // XOS_BENCHMARK_XCOM_PLAIN_COUNTER_H

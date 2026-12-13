/**
 * @file record.h
 * @brief Heterogeneous field and automatically inferred leaf fixtures.
 */

#ifndef BENCHMARK_MEMORA_RECORD_H
#define BENCHMARK_MEMORA_RECORD_H

#include "components/memora/memora.h"

namespace Fixture {

/**
 * @brief A copyable leaf intentionally omitting a field list.
 */
class Number final {
public:

    /**
     * @brief Immutable after publication for scalar readback tests.
     */
    int value_;

    /**
     * @brief Builds a value with a deterministic failure injection in throwing builds.
     * @param value Negative inputs exercise exceptional construction.
     * @throws int For a negative input with exceptions enabled.
     */
    explicit Number(int value)
#if !defined(__cpp_exceptions) && !defined(_CPPUNWIND)
        noexcept
#endif
        : value_(value) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        if (value < 0) {
            throw value;
        }
#endif
    }
};

/**
 * @brief A record with a single managed field of a different type.
 */
struct Record final {
    /**
     * @brief Strong edge to the current number.
     */
    XOS::Memora::Field<Number> number_;

    /**
     * @brief Declares the unique reference for shorthand access and precise scanning.
     */
    MEMORA_FIELDS(&Record::number_)
};

}

#endif

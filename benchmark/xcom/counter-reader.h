/**
 * @file counter-reader.h
 * @brief Defines a second IID for exercising interface traversal and identity.
 */

#ifndef XOS_BENCHMARK_XCOM_COUNTER_READER_H
#define XOS_BENCHMARK_XCOM_COUNTER_READER_H

#include "counter.h"

namespace XOS::Xcom::Test {

/**
 * @brief Names the smaller read-only ABI of the same counter object.
 */
struct CounterReader {
    /**
     * @brief Native operations for this independent interface.
     */
    struct VTable;

    /**
     * @brief Identifier of the read-only counter interface.
     */
    static constexpr Id id_ = MakeId("fcd89cb1-1e95-4f01-9715-cbabbb236862");

    /**
     * @brief Bind the read method for this interface.
     * @tparam Object Type supplying Read.
     */
    template <class Object>
    static const VTable table_;
};

}  // namespace XOS::Xcom::Test

#endif  // XOS_BENCHMARK_XCOM_COUNTER_READER_H

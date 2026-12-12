/**
 * @file counter-reader-table.h
 * @brief Defines the operation table for the read-only counter fixture.
 */

#ifndef XOS_BENCHMARK_XCOM_COUNTER_READER_TABLE_H
#define XOS_BENCHMARK_XCOM_COUNTER_READER_TABLE_H

#include "counter-reader.h"

namespace XOS::Xcom::Test {

/**
 * @brief Native table for the read-only counter interface.
 */
struct CounterReader::VTable {
    /**
     * @brief Common identity and reference counting operations.
     */
    XComInterfaceOps base_;

    /**
     * @brief Read the counter.
     * @param object Borrowed counter object.
     * @return Current counter value.
     */
    uint32_t(XCOM_CALL* read_)(void* object) XCOM_NOEXCEPT;
};

/**
 * @brief Read-only table instantiated for the component's concrete type.
 * @tparam Object Component implementing Read.
 */
template <class Object>
inline constinit const CounterReader::VTable CounterReader::table_{
    Object::Operations(),
    &Object::template Bind<&Object::Read>};

}  // namespace XOS::Xcom::Test

#endif  // XOS_BENCHMARK_XCOM_COUNTER_READER_TABLE_H

/**
 * @file value.h
 * @brief Expose non-owning expression handles and explicit mutation.
 */

#ifndef PARALLIX_CORE_IR_VALUE_H
#define PARALLIX_CORE_IR_VALUE_H

#include <cstddef>
#include <cstdint>

namespace XOS::Parallix {

/**
 * @brief Borrow a node only while its recording callback is active. Copies share a value.
 */
struct Value {
    /**
     * @brief Unique recording token, checked even after the originating callback returns.
     */
    std::uint64_t recording_;

    /**
     * @brief Node position or opaque aggregate slot in the active recording.
     */
    std::size_t index_;

    /**
     * @brief Select a tuple member, vector component or matrix row at recording time.
     * @param index Zero-based static component or row index.
     * @return Member, scalar or row handle without a device gather.
     * @throws std::logic_error For an unsupported handle, invalid index or scope.
     */
    [[nodiscard]] Value operator[](std::size_t index) const;

    /**
     * @brief Read a buffer, fixed array, pointer view, vector or matrix element now.
     * @param index Current lane for Buffer, any u32 for fixed arrays and views. Out-of-range reads
     * give zero.
     * @return A snapshot unaffected by subsequent writes.
     * @throws std::logic_error For an invalid scope, type or operation.
     */
    [[nodiscard]] const Value operator[](Value index) const;

    /**
     * @brief Record a buffer or mutable array write.
     * @param index Current lane for Buffer, any u32 for private or atomic arrays.
     * @param value Scalar matching the array element type.
     * @throws std::logic_error For an invalid scope, type or operation.
     */
    void Store(Value index, Value value) const;

    /**
     * @brief Read a mutable local.
     * @return A snapshot of the local.
     * @throws std::logic_error For an invalid scope, type or operation.
     */
    [[nodiscard]] Value Get() const;

    /**
     * @brief Update a mutable local.
     * @param value New floating value.
     * @throws std::logic_error For an invalid scope, type or operation.
     */
    void Set(Value value) const;
};

}  // namespace XOS::Parallix

#endif

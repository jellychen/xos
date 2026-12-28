/**
 * @file value.cc
 * @brief Implement value operations for a recorded program.
 */

#include "value.h"

#include "../nodes/array-access.h"
#include "../nodes/fabric-access.h"
#include "../nodes/linear-access.h"
#include "../nodes/linear.h"
#include "../nodes/tuple-access.h"
#include "recording.h"

#include <stdexcept>

namespace XOS::Parallix {

/**
 * @brief Project a tuple member, vector component or matrix row.
 * @param index Zero-based logical index.
 * @return Original tuple member, scalar or scoped row vector.
 * @throws std::logic_error For an invalid handle, scope or static index.
 */
Value Value::operator[](std::size_t index) const {
    if (const auto members = Detail::ReadTuple(*this)) {
        return members->at(index);
    }
    const auto data = Detail::ReadLinear(*this);
    if (index >= data->rows_) {
        throw std::out_of_range("Static vector or matrix index out of range");
    }
    if (!data->columns_) {
        return data->elements_[index];
    }
    return Vec(std::span(data->elements_).subspan(index * data->columns_, data->columns_));
}

/**
 * @brief Read a buffer, fixed array, pointer view, vector or matrix element now.
 * @param index Current lane for Buffer, any u32 for fixed arrays and views. Out-of-range reads give
 * zero.
 * @return A snapshot unaffected by subsequent writes.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
const Value Value::operator[](Value index) const {
    if (Detail::IsLinear(*this)) {
        return Detail::LinearIndex(*this, index);
    }
    if (Detail::IsFabric(*this)) {
        return Detail::HasFabricRows(*this) ? Detail::FabricRow(*this, index)
                                            : AtomicLoad(*this, index);
    }
    if (Detail::IsArray(*this)) {
        return Detail::ArrayLoad(*this, index);
    }
    return Detail::Emit(Op::LOAD, {*this, index});
}

/**
 * @brief Record a buffer or mutable array write.
 * @param index Current lane for Buffer, any u32 for private or atomic arrays.
 * @param value Scalar matching the array element type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
void Value::Store(Value index, Value value) const {
    if (Detail::IsFabric(*this)) {
        (void)AtomicExchange(*this, index, value);
        return;
    }
    if (Detail::IsArray(*this)) {
        Detail::ArrayStore(*this, index, value);
        return;
    }
    Detail::Emit(Op::STORE, {*this, index, value});
}

/**
 * @brief Read a mutable local.
 * @return A snapshot of the local.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Value::Get() const {
    return Detail::Emit(Op::GET, {*this});
}

/**
 * @brief Update a mutable local.
 * @param value New floating value.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
void Value::Set(Value value) const {
    Detail::Emit(Op::SET, {*this, value});
}

}  // namespace XOS::Parallix

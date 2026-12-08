/**
 * @file value.cc
 * @brief Implements configuration value ownership and typed access.
 */

#include "value.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Common {

/**
 * @brief Store a true or false alternative.
 * @param boolean Flag to store.
 */
Value::Value(bool boolean) noexcept : data_(boolean) {
}

/**
 * @brief Store the exact integer alternative.
 * @param integer Signed integer to store.
 */
Value::Value(std::int64_t integer) noexcept : data_(integer) {
}

/**
 * @brief Store a finite number.
 * @param number Floating-point number to validate and store.
 * @throws std::invalid_argument If the input is not finite.
 */
Value::Value(double number) : data_(number) {
    if (!std::isfinite(number)) {
        throw std::invalid_argument("Value requires a finite number");
    }
}

/**
 * @brief Transfer an owned string.
 * @param text Bytes held by the string.
 */
Value::Value(std::string text) noexcept : data_(std::move(text)) {
}

/**
 * @brief Copy a null-terminated string into the text alternative.
 * @param text Borrowed pointer to terminated text.
 * @throws std::invalid_argument If text is null.
 * @throws std::bad_alloc If string storage cannot be allocated.
 */
Value::Value(const char* text) {
    if (!text) {
        throw std::invalid_argument("Value requires a non-null string");
    }
    data_.emplace<std::string>(text);
}

/**
 * @brief Give the array a shared immutable owner.
 * @param items Elements moved into the array payload.
 * @throws std::bad_alloc If the owner cannot be allocated.
 */
Value::Value(Array items) : data_(std::make_shared<const Array>(std::move(items))) {
}

/**
 * @brief Give the object a shared immutable owner.
 * @param object Properties moved into the object payload.
 * @throws std::bad_alloc If the owner cannot be allocated.
 */
Value::Value(Object object) : data_(std::make_shared<const Object>(std::move(object))) {
}

/**
 * @brief Construct a replacement before modifying the current value.
 * @param other Value to copy.
 * @return This instance.
 * @throws std::bad_alloc If a scalar string cannot be copied.
 */
Value& Value::operator=(const Value& other) {
    return *this = Value(other);
}

/**
 * @brief Move the payload and restore the null invariant in the source.
 * @param other Value to move from.
 */
Value::Value(Value&& other) noexcept : data_(std::exchange(other.data_, Storage{})) {
}

/**
 * @brief Transfer the payload while preserving self-move and null-source behavior.
 * @param other Value to move from.
 * @return This instance.
 */
Value& Value::operator=(Value&& other) noexcept {
    if (this != &other) {
        data_ = std::exchange(other.data_, Storage{});
    }
    return *this;
}

/**
 * @brief Inspect the discriminator for the null alternative.
 * @return True if this value is null.
 */
bool Value::IsNull() const noexcept {
    return std::holds_alternative<std::monostate>(data_);
}

/**
 * @brief Resolve the shared array owner when the value stores an array.
 * @return Borrowed items or nullptr.
 */
const Value::Array* Value::GetArray() const noexcept {
    const auto* array = std::get_if<std::shared_ptr<const Array>>(&data_);
    return array ? array->get() : nullptr;
}

/**
 * @brief Resolve the shared object owner when the value stores an object.
 * @return Borrowed object or nullptr.
 */
const Value::Object* Value::GetObject() const noexcept {
    const auto* object = std::get_if<std::shared_ptr<const Object>>(&data_);
    return object ? object->get() : nullptr;
}

/**
 * @brief Use a borrowed key to search the immutable dictionary.
 * @param name Exact property name.
 * @return Borrowed property value or nullptr on lookup failure.
 */
const Value* Value::Find(std::string_view name) const {
    const auto* object = GetObject();
    if (!object) {
        return nullptr;
    }
    const auto found = object->entries_.find(name);
    return found == object->entries_.end() ? nullptr : &found->second;
}

}  // namespace XOS::Common

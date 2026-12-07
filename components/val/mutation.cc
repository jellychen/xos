/**
 * @file mutation.cc
 * @brief Implements guarded edits with copy-on-write for shared containers.
 */

#include "value.h"

#include "payload.h"

#include <memory>
#include <utility>

namespace XOS::Val {

/**
 * @brief Replace a unique object entry in place or prepare an independent object before commit.
 * @param key Exact key bytes, borrowed until the edit completes.
 * @param value New entry value.
 * @return True when the edit succeeds or false when the handle cannot be edited as an object.
 * @throws std::bad_alloc If allocating packed storage fails.
 * @throws std::length_error If the new packed size cannot be represented.
 */
bool Value::Set(std::string_view key, Value value) {
    if (read_only_ || type_ != Type::OBJECT) {
        return false;
    }

    auto*         payload = HasPayload() ? data_.payload_ : nullptr;
    std::uint32_t hash    = 0;
    std::uint32_t slot    = 0;
    if (auto* member = payload ? payload->FindMember(key, hash, slot) : nullptr) {
        // Acquire the final release from other readers before writing a slot in place.
        if (payload->references_.load(std::memory_order_acquire) == 1) {
            member->value_ = std::move(value);
        } else {
            const auto index = static_cast<std::size_t>(member - payload->Members());
            Value      replacement(Type::OBJECT, payload->CopyObject(nullptr, index));
            replacement.data_.payload_->Members()[index].value_ = std::move(value);
            *this                                               = std::move(replacement);
        }
    } else {
        Member     entry{key, std::move(value)};
        const bool unique = payload && payload->references_.load(std::memory_order_acquire) == 1;
        if (unique && payload->has_object_reserve_ && payload->TryAppendMember(entry, hash, slot)) {
            return true;
        }
        *this = Value(
            Type::OBJECT,
            payload ? payload->GrowObject(entry, unique, hash, slot)
                    : Detail::Payload::StartObject(entry));
    }
    return true;
}

/**
 * @brief Replace an existing indexed element, detaching if a snapshot shares the array.
 * @param index Zero-based offset.
 * @param value New element value.
 * @return True when the element exists and can be edited.
 * @throws std::bad_alloc If detaching the array fails.
 */
bool Value::Set(std::size_t index, Value value) {
    if (read_only_ || type_ != Type::ARRAY || !HasPayload() || index >= data_.payload_->size_) {
        return false;
    }

    auto* source = data_.payload_;
    auto* items  = source->Elements();
    if (source->references_.load(std::memory_order_acquire) == 1) {
        items[index] = std::move(value);
        return true;
    }

    // Retain the surviving elements without retaining the value this write replaces.
    const auto size = source->size_;
    auto* copy   = Detail::Payload::Allocate(Type::ARRAY, Detail::PackedSize(size, sizeof(Value)));
    auto* output = copy->Data<Value>();
    std::uninitialized_copy_n(items, index, output);
    std::construct_at(output + index, std::move(value));
    const auto suffix = index + 1;
    std::uninitialized_copy_n(items + suffix, size - suffix, output + suffix);
    copy->size_ = size;
    *this       = Value(Type::ARRAY, copy);
    return true;
}

/**
 * @brief Add an element in place when the array has a uniquely owned spare slot.
 * @param value New element value.
 * @return True when the handle can be edited as an array.
 * @throws std::bad_alloc If allocating the expanded array fails.
 * @throws std::length_error If the new packed size cannot be represented.
 */
bool Value::Append(Value value) {
    if (read_only_ || type_ != Type::ARRAY) {
        return false;
    }
    Value* movable = nullptr;
    if (HasPayload()) {
        auto* payload = data_.payload_;
        if (payload->references_.load(std::memory_order_acquire) == 1) {
            if (payload->has_owned_array_) {
                payload->Data<std::vector<Value>>()->push_back(std::move(value));
                ++payload->size_;
                return true;
            }
            movable = payload->Data<Value>();
            if (payload->spare_items_ != 0) {
                std::construct_at(movable + payload->size_, std::move(value));
                ++payload->size_;
                --payload->spare_items_;
                return true;
            }
        }
    }
    *this = PackArray(GetArray(), &value, movable);
    return true;
}

}  // namespace XOS::Val

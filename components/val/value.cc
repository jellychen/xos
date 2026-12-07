/**
 * @file value.cc
 * @brief Implements packed values and allocation-free traversal and release.
 */

#include "value.h"

#include "payload.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <utility>

namespace XOS::Val {

/**
 * @brief Validate and store a finite number.
 * @param number Finite double to store.
 * @throws std::invalid_argument If the number is not finite.
 */
Value::Value(double number) : type_(Type::DOUBLE) {
    if (!std::isfinite(number)) {
        Detail::Fail<std::invalid_argument>("Val requires a finite number");
    }
    data_.number_ = number;
}

/**
 * @brief Store short text inline and pack long text in one block.
 * @param text Borrowed bytes to copy.
 * @throws std::bad_alloc If packed text cannot be allocated.
 */
Value::Value(std::string_view text) : type_(Type::STRING) {
    if (text.size() <= sizeof(data_.text_)) {
        data_.text_[0] = 0;
        if (!text.empty()) {
            std::memcpy(data_.text_, text.data(), text.size());
        }
        text_size_ = static_cast<std::uint8_t>(text.size());
    } else {
        auto* payload = Detail::Payload::Allocate(Type::STRING, text.size());
        std::memcpy(payload->Data<char>(), text.data(), text.size());
        payload->size_ = text.size();
        data_.payload_ = payload;
        text_size_     = heap_marker_;
    }
}

/**
 * @brief Adopt large text data without copying its bytes.
 * @param text Source whose buffer is moved only after allocation succeeds.
 * @throws std::bad_alloc If allocating the ownership header fails.
 */
Value::Value(std::string&& text) {
    // Keep small values packed and avoid holding a buffer much larger than the message.
    if (text.size() < sizeof(std::string) || text.capacity() - text.size() > text.size()) {
        *this = Value(std::string_view(text));
        return;
    }
    auto* payload  = Detail::Payload::Allocate(Type::STRING, sizeof(std::string));
    payload->size_ = text.size();
    std::construct_at(payload->Data<std::string>(), std::move(text));
    payload->has_owned_text_ = true;
    type_                    = Type::STRING;
    text_size_               = heap_marker_;
    data_.payload_           = payload;
}

/**
 * @brief Treat null pointers as null and copy other C strings.
 * @param text Null pointer or null-terminated text.
 * @throws std::bad_alloc If packed text cannot be allocated.
 */
Value::Value(const char* text) : Value(text ? Value(std::string_view{text}) : Value{}) {
}

/**
 * @brief Copy borrowed binary data inline or into one packed allocation.
 * @param bytes Source bytes.
 * @return Independently owned buffer.
 * @throws std::bad_alloc If packed storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Value Value::Buffer(std::span<const std::byte> bytes) {
    Value result(Type::BUFFER, nullptr);
    if (bytes.size() <= sizeof(result.data_.bytes_)) {
        result.data_.bytes_[0] = 0;
        if (!bytes.empty()) {
            std::memcpy(result.data_.bytes_, bytes.data(), bytes.size());
        }
        result.text_size_ = static_cast<std::uint8_t>(bytes.size());
        return result;
    }
    auto* payload = Detail::Payload::Allocate(Type::BUFFER, bytes.size());
    std::memcpy(payload->Data<std::uint8_t>(), bytes.data(), bytes.size());
    payload->size_ = bytes.size();
    return Value(Type::BUFFER, payload);
}

/**
 * @brief Adopt a byte vector's allocation, or inline a small payload.
 * @param bytes Source vector consumed after construction succeeds.
 * @return Owning buffer with the original bytes.
 * @throws std::bad_alloc If the ownership header cannot be allocated.
 */
Value Value::TakeBuffer(std::vector<std::uint8_t>&& bytes) {
    return TakeBufferRange(std::move(bytes), 0, bytes.size());
}

/**
 * @brief Adopt a whole vector or a validated subrange, inlining tiny ranges.
 * @param bytes Original allocation.
 * @param offset Offset to the first payload byte.
 * @param size Number of payload bytes.
 * @return Owned buffer view over the selected range.
 * @throws std::bad_alloc If the ownership header cannot be allocated.
 */
Value Value::TakeBufferRange(
    std::vector<std::uint8_t>&& bytes,
    std::size_t                 offset,
    std::size_t                 size) {
    if (size <= sizeof(Storage::bytes_)) {
        auto result = Buffer(std::span<const std::uint8_t>(bytes).subspan(offset, size));
        bytes.clear();
        return result;
    }
    auto* payload  = Detail::Payload::Allocate(Type::BUFFER, sizeof(Detail::BufferOwner));
    payload->size_ = size;
    ::new (static_cast<void*>(payload->Data<Detail::BufferOwner>()))
        Detail::BufferOwner{std::move(bytes), offset};
    payload->has_owned_buffer_ = true;
    return Value(Type::BUFFER, payload);
}

/**
 * @brief Adopt a packed allocation or inline the empty container tag.
 * @param type Value type carried by the handle.
 * @param payload Owned reference or nullptr.
 */
Value::Value(Type type, Detail::Payload* payload) noexcept : type_(type) {
    if (payload) {
        data_.payload_ = payload;
        text_size_     = heap_marker_;
    }
}

/**
 * @brief Copy array handles directly into one contiguous allocation.
 * @param items Borrowed input items.
 * @return Packed array.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Value Value::Array(std::span<const Value> items) {
    return PackArray(items, nullptr);
}

/**
 * @brief Adopt a well-sized vector buffer or relocate its elements into compact storage.
 * @param items Mutable sequence consumed only after the allocation succeeds.
 * @return Array that owns the sequence.
 * @throws std::bad_alloc If allocating storage fails.
 */
Value Value::TakeArray(std::vector<Value>&& items) {
    constexpr std::size_t kMinAdoptedItems = 16;
    if (items.size() < kMinAdoptedItems || items.capacity() - items.size() > items.size()) {
        auto packed = PackArray(items, nullptr, items.data());
        std::vector<Value>{}.swap(items);
        return packed;
    }
    auto* payload  = Detail::Payload::Allocate(Type::ARRAY, sizeof(std::vector<Value>));
    payload->size_ = items.size();
    std::construct_at(payload->Data<std::vector<Value>>(), std::move(items));
    payload->has_owned_array_ = true;
    Value result(Type::ARRAY, payload);
    result.text_size_ = adopted_array_marker_;
    return result;
}

/**
 * @brief Transfer existing array handles and optionally add a trailing value to the same block.
 * @param items Input elements and count.
 * @param extra Trailing value to move, or nullptr.
 * @param movable Uniquely owned input elements to move, or nullptr to copy.
 * @return Packed array.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Value Value::PackArray(std::span<const Value> items, Value* extra, Value* movable) {
    if (items.empty() && !extra) {
        return Value(Type::ARRAY, nullptr);
    }
    const auto bytes = Detail::PackedSize(items.size(), sizeof(Value), extra ? sizeof(Value) : 0);
    const auto size  = bytes / sizeof(Value);
    constexpr auto maxDataBytes =
        (std::numeric_limits<std::size_t>::max)() - sizeof(Detail::Payload);
    std::size_t spare = 0;
    if (extra && bytes <= maxDataBytes) {
        // Bulk construction stays exact. Incremental growth leaves room for another half.
        spare = std::min(
            {size / 2,
             (maxDataBytes - bytes) / sizeof(Value),
             std::size_t{(std::numeric_limits<std::uint32_t>::max)()}});
    }
    auto* payload = Detail::Payload::Allocate(Type::ARRAY, bytes + spare * sizeof(Value));
    auto* output  = payload->Data<Value>();
    if (movable) {
        // Moving heap owners avoids refcount updates. Inline values can simply be copied.
        for (std::size_t index = 0; index < items.size(); ++index) {
            if (movable[index].HasPayload()) {
                std::construct_at(output + index, std::move(movable[index]));
            } else {
                std::construct_at(output + index, movable[index]);
            }
        }
    } else if (!items.empty()) {
        std::uninitialized_copy_n(items.data(), items.size(), output);
    }
    if (extra) {
        std::construct_at(output + items.size(), std::move(*extra));
    }
    payload->size_        = size;
    payload->spare_items_ = static_cast<std::uint32_t>(spare);
    return Value(Type::ARRAY, payload);
}

/**
 * @brief Pack the object and retain its member values.
 * @param members Borrowed input members.
 * @return Packed object.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Value Value::Object(std::span<const Member> members) {
    return Value(Type::OBJECT, Detail::PackObject(members));
}

/**
 * @brief Pack keys and transfer ownership from a prepared member vector.
 * @param members Mutable members cleared only after packing succeeds.
 * @return Packed object in first insertion order.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Value Value::TakeObject(std::vector<Member>&& members) {
    Value result(Type::OBJECT, Detail::PackMovedObject(members));
    members.clear();
    return result;
}

/**
 * @brief Forward initializer-list construction to the span overload.
 * @param members Borrowed members.
 * @return Packed object.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Value Value::Object(std::initializer_list<Member> members) {
    return Object(std::span<const Member>(members.begin(), members.size()));
}

/**
 * @brief Read immutable text from its inline or packed representation.
 * @return Borrowed byte view or no value on mismatch.
 */
std::optional<std::string_view> Value::GetString() const& noexcept {
    if (type_ != Type::STRING) {
        return std::nullopt;
    }
    if (HasPayload()) {
        const auto* payload = data_.payload_;
        const auto* bytes =
            payload->has_owned_text_ ? payload->Data<std::string>()->data() : payload->Data<char>();
        return std::string_view(bytes, payload->size_);
    }
    return std::string_view(data_.text_, text_size_);
}

/**
 * @brief Borrow inline, packed or adopted binary storage.
 * @return An engaged byte span for a buffer value, or no value on type mismatch.
 */
std::optional<std::span<const std::uint8_t>> Value::GetBuffer() const& noexcept {
    if (type_ != Type::BUFFER) {
        return std::nullopt;
    }
    if (HasPayload()) {
        const auto* payload = data_.payload_;
        if (payload->has_owned_buffer_) {
            const auto* owner = payload->Data<Detail::BufferOwner>();
            return std::span<const std::uint8_t>(
                owner->bytes_.data() + owner->offset_, payload->size_);
        }
        const auto* bytes = payload->Data<std::uint8_t>();
        return std::span<const std::uint8_t>(bytes, payload->size_);
    }
    return std::span<const std::uint8_t>(data_.bytes_, text_size_);
}

/**
 * @brief Resolve the packed address without a dependent read of the allocation's layout flag.
 * @return Contiguous elements of the held nonempty array.
 */
const Value* Value::ArrayElements() const noexcept {
    const auto* payload = data_.payload_;
    return text_size_ == heap_marker_ ? payload->Data<Value>()
                                      : payload->Data<std::vector<Value>>()->data();
}

/**
 * @brief Read the contiguous array without taking a new reference.
 * @return Borrowed items or an empty span.
 */
std::span<const Value> Value::GetArray() const& noexcept {
    if (type_ == Type::ARRAY) {
        if (text_size_ == heap_marker_) {
            return {data_.payload_->Data<Value>(), data_.payload_->size_};
        }
        if (text_size_ == adopted_array_marker_) {
            return {data_.payload_->Data<std::vector<Value>>()->data(), data_.payload_->size_};
        }
    }
    return {};
}

/**
 * @brief Read contiguous members in insertion order.
 * @return Borrowed members or an empty span.
 */
std::span<const Member> Value::GetMembers() const& noexcept {
    if (type_ == Type::OBJECT && HasPayload()) {
        return {data_.payload_->Members(), data_.payload_->size_};
    }
    return {};
}

/**
 * @brief Check an index against the borrowed array size.
 * @param index Zero-based offset.
 * @return Borrowed item or nullptr.
 */
const Value* Value::At(std::size_t index) const& noexcept {
    if (type_ == Type::ARRAY) {
        if (text_size_ == heap_marker_) {
            const auto* payload = data_.payload_;
            return index < payload->size_ ? payload->Data<Value>() + index : nullptr;
        }
        if (text_size_ == adopted_array_marker_) {
            const auto* payload = data_.payload_;
            return index < payload->size_ ? payload->Data<std::vector<Value>>()->data() + index
                                          : nullptr;
        }
    }
    return nullptr;
}

/**
 * @brief Search object members or parse a bounded decimal array offset.
 * @param key Exact object key or unsigned decimal index.
 * @return Borrowed child or nullptr.
 */
const Value* Value::Find(std::string_view key) const& noexcept {
    if (!HasPayload()) {
        return nullptr;
    }
    if (type_ == Type::OBJECT) {
        const auto* member = data_.payload_->FindMember(key);
        return member ? &member->value_ : nullptr;
    }
    if (type_ == Type::ARRAY && !key.empty()) {
        if (key.size() == 1) {
            const auto index =
                static_cast<unsigned int>(static_cast<unsigned char>(key.front())) - '0';
            return index <= 9 && index < data_.payload_->size_ ? ArrayElements() + index : nullptr;
        }
        std::size_t index;
        const auto* end    = key.data() + key.size();
        const auto  parsed = std::from_chars(key.data(), end, index);
        if (parsed.ec == std::errc{} && parsed.ptr == end && index < data_.payload_->size_) {
            return ArrayElements() + index;
        }
    }
    return nullptr;
}

/**
 * @brief Drain unshared allocations with an intrusive work list and constant stack usage.
 */
void Value::DestroyPayload() noexcept {
    auto* pending  = data_.payload_;
    pending->next_ = nullptr;

    // Detach child references before destroying their handles. Shared children stay alive.
    const auto detach = [&pending](Value& child) {
        if (child.HasPayload()) {
            child.data_.payload_->Drop(pending);
            // The imminent destructor only needs to know the reference was already dropped.
            child.text_size_ = 0;
        }
    };

    while (pending) {
        auto* payload = pending;
        pending       = payload->next_;

        if (payload->type_ == Type::ARRAY) {
            auto* items = payload->Elements();
            if (payload->has_owned_array_) {
                auto* array = payload->Data<std::vector<Value>>();
                // Keep descendant destruction on the same work list before the vector unwinds.
                for (auto& item : *array) {
                    detach(item);
                }
                std::destroy_at(array);
            } else {
                for (std::size_t index = 0; index < payload->size_; ++index) {
                    detach(items[index]);
                    std::destroy_at(items + index);
                }
            }
        } else if (payload->type_ == Type::OBJECT) {
            auto* members = payload->Members();
            for (std::size_t index = 0; index < payload->size_; ++index) {
                detach(members[index].value_);
                std::destroy_at(members + index);
            }
        } else if (payload->type_ == Type::BUFFER) {
            if (payload->has_owned_buffer_) {
                std::destroy_at(payload->Data<Detail::BufferOwner>());
            }
        } else if (payload->has_owned_text_) {
            std::destroy_at(payload->Data<std::string>());
        }
        payload->Deallocate();
    }
}

}  // namespace XOS::Val

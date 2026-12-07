/**
 * @file payload.cc
 * @brief Implements packed ownership and cache-local object lookup.
 */

#include "payload.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>

namespace XOS::Val::Detail {
namespace {

/** @brief Maximum number of input members searched without allocating hash buckets. */
constexpr std::size_t kLinearLimit = 4;

/** @brief Largest input that can use a half-full 32-bit bucket table at bulk construction. */
constexpr std::size_t kMaxMembers = std::size_t{1} << 30;

/** @brief Sentinel for objects whose key data uses more than the inline byte count. */
constexpr auto kWideKeyBytes = (std::numeric_limits<std::uint16_t>::max)();

/**
 * @brief Tracks the key region placed after the reserved members of a growing object.
 */
struct ObjectReserve {
    /** @brief Number of live key bytes. */
    std::size_t key_size_;
    /** @brief Number of bytes available for keys. */
    std::size_t key_capacity_;
};

/** @brief Verify reuse of the reference count for the destruction work list. */
static_assert(std::is_trivially_destructible_v<std::atomic<std::size_t>>);

/** @brief Let Value retain the first, pointer-interconvertible member without exposing the layout.
 */
static_assert(std::is_standard_layout_v<Payload>);
static_assert(offsetof(Payload, references_) == 0);

/** @brief Every indexed object has at least 16 buckets, preserving member alignment. */
static_assert((16 * sizeof(std::uint32_t)) % alignof(Member) == 0);
static_assert(alignof(Payload) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__);
static_assert(alignof(Payload) % alignof(std::uint32_t) == 0);
static_assert(alignof(Member) % alignof(ObjectReserve) == 0);

/**
 * @brief Compute the number of member slots reserved for a growing object.
 * @param buckets Number of hash buckets, or zero for a small object.
 * @return Capacity supported by the lookup layout.
 */
std::size_t ReservedMembers(std::size_t buckets) noexcept {
    // Small increases can reuse a half-full index without immediately doubling it.
    return buckets == 0 ? kLinearLimit : std::min(kMaxMembers, buckets / 8 * 5);
}

/**
 * @brief Locate reservation metadata after an object's index and reserved member slots.
 * @param payload Object with reserve metadata.
 * @return Borrowed reservation record.
 */
const ObjectReserve* KeyReserve(const Payload& payload) noexcept {
    const auto buckets = payload.BucketCount();
    const auto offset = buckets * sizeof(std::uint32_t) + ReservedMembers(buckets) * sizeof(Member);
    return reinterpret_cast<const ObjectReserve*>(payload.Data<std::byte>() + offset);
}

/**
 * @brief Locate writable reservation metadata for an object.
 * @param payload Object with reserve metadata.
 * @return Borrowed reservation record.
 */
ObjectReserve* KeyReserve(Payload& payload) noexcept {
    return const_cast<ObjectReserve*>(KeyReserve(std::as_const(payload)));
}

/**
 * @brief Select the smallest index for an object's logical member count.
 * @param count Number of member slots required, limited to kMaxMembers.
 * @return Power-of-two bucket count or zero for a small object.
 */
std::size_t ObjectBuckets(std::size_t count) noexcept {
    return count <= kLinearLimit ? 0 : std::bit_ceil(count * 2);
}

/**
 * @brief Allocate an object and locate its key region before initializing entries or buckets.
 * @param count Number of member slots required.
 * @param buckets Bucket count chosen by the caller.
 * @param keyBytes Number of key bytes needed.
 * @return Owned allocation and pointer to the first key byte.
 */
std::pair<Payload*, char*>
AllocateGrowingObject(std::size_t count, std::size_t buckets, std::size_t keyBytes) {
    auto keyOffset = PackedSize(count, sizeof(Member), PackedSize(buckets, sizeof(std::uint32_t)));
    bool reserve   = false;
    const auto required  = PackedSize(1, sizeof(Payload), PackedSize(keyBytes, 1, keyOffset));
    const auto remaining = (std::numeric_limits<std::size_t>::max)() - required;
    const auto spare     = ReservedMembers(buckets) - count;
    if (spare != 0 && remaining >= sizeof(ObjectReserve) &&
        spare <= (remaining - sizeof(ObjectReserve)) / sizeof(Member)) {
        const auto spareBytes = spare * sizeof(Member) + sizeof(ObjectReserve);
        keyOffset += spareBytes;
        keyBytes += std::min(std::max(std::size_t{16}, keyBytes / 2), remaining - spareBytes);
        reserve = true;
    }
    auto* payload         = Payload::Allocate(Type::OBJECT, PackedSize(keyBytes, 1, keyOffset));
    payload->bucket_mask_ = buckets == 0 ? 0 : static_cast<std::uint32_t>(buckets - 1);
    payload->has_object_reserve_ = reserve;
    if (reserve) {
        std::construct_at(
            reinterpret_cast<ObjectReserve*>(
                payload->Data<std::byte>() + keyOffset - sizeof(ObjectReserve)),
            ObjectReserve{0, keyBytes});
    }
    return {payload, payload->Data<char>() + keyOffset};
}

}  // namespace

/**
 * @brief Compute a byte count before performing arithmetic that could overflow.
 * @param count Number of equal-sized entries.
 * @param stride Positive size of one entry.
 * @param extra Additional bytes.
 * @return Total byte count.
 * @throws std::length_error If the size exceeds the address range.
 */
std::size_t PackedSize(std::size_t count, std::size_t stride, std::size_t extra) {
    if (count > (std::numeric_limits<std::size_t>::max() - extra) / stride) {
        Fail<std::length_error>("Val payload is too large");
    }
    return count * stride + extra;
}

/**
 * @brief Initialize an aligned header at the start of its allocation.
 * @param type Kind of payload.
 * @param storage Allocated storage, including the head and trailing data.
 * @return Header owning a reference to the block.
 */
static Payload* InitializePayload(Type type, std::byte* storage) noexcept {
    auto* payload  = ::new (static_cast<void*>(storage)) Payload{};
    payload->type_ = type;
    if (type == Type::ARRAY) {
        payload->spare_items_     = 0;
        payload->has_owned_array_ = false;
    } else if (type == Type::STRING) {
        payload->has_owned_text_ = false;
    } else if (type == Type::BUFFER) {
        payload->has_owned_buffer_ = false;
    }
    return payload;
}

Payload* Payload::Allocate(Type type, std::size_t bytes) {
    return InitializePayload(type, new std::byte[PackedSize(1, sizeof(Payload), bytes)]);
}

Payload* Payload::TryAllocate(Type type, std::size_t bytes) noexcept {
    if (bytes > (std::numeric_limits<std::size_t>::max)() - sizeof(Payload)) {
        return nullptr;
    }
    auto* storage = new (std::nothrow) std::byte[sizeof(Payload) + bytes];
    return storage ? InitializePayload(type, storage) : nullptr;
}

/**
 * @brief Return packed storage to the allocator.
 */
void Payload::Deallocate() noexcept {
    auto* storage = reinterpret_cast<std::byte*>(this);
    std::destroy_at(this);
    delete[] storage;
}

/**
 * @brief Use the cached count unless a large bulk object needs a wider total.
 * @return Number of initialized key bytes.
 */
std::size_t Payload::ObjectKeyBytes() const noexcept {
    if (object_key_bytes_ != kWideKeyBytes) {
        return object_key_bytes_;
    }
    if (has_object_reserve_) {
        return KeyReserve(*this)->key_size_;
    }
    const auto* members = Members();
    std::size_t bytes   = 0;
    // This sum fits because every key already occupies the same allocation.
    for (std::size_t index = 0; index < size_; ++index) {
        bytes += members[index].key_.size();
    }
    return bytes;
}

/**
 * @brief Track key bytes without adding a wide counter to small objects.
 * @param bytes Number of initialized key bytes.
 */
void Payload::SetObjectKeyBytes(std::size_t bytes) noexcept {
    object_key_bytes_ = static_cast<std::uint16_t>(std::min(bytes, std::size_t{kWideKeyBytes}));
    if (has_object_reserve_) {
        KeyReserve(*this)->key_size_ = bytes;
    }
}

/**
 * @brief Copy a nonempty object without hashing keys or probing buckets again.
 * @param deferred Optional output flag for heap-backed children omitted during a deep copy.
 * @param omitted Index of a value to leave null, or the maximum size.
 * @return Owned clone of the packed index, keys and selected child handles.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Payload* Payload::CopyObject(bool* deferred, std::size_t omitted) const {
    const auto* input       = Members();
    const auto  keys        = input[0].key_.data();
    const auto  indexSize   = BucketCount() * sizeof(std::uint32_t);
    const auto  keyOffset   = indexSize + size_ * sizeof(Member);
    const auto  keySize     = ObjectKeyBytes();
    auto*       copy        = Allocate(Type::OBJECT, keyOffset + keySize);
    copy->bucket_mask_      = bucket_mask_;
    copy->object_key_bytes_ = object_key_bytes_;

    // Packed keys are contiguous in insertion order, including zero-length keys.
    if (indexSize != 0) {
        std::memcpy(copy->Data<std::byte>(), Data<std::byte>(), indexSize);
    }
    auto* output   = copy->Members();
    auto* keyBytes = copy->Data<char>() + keyOffset;
    if (keySize != 0) {
        std::memcpy(keyBytes, keys, keySize);
    }
    for (std::size_t index = 0; index < size_; ++index) {
        const auto&            member = input[index];
        const std::string_view key(keyBytes, member.key_.size());
        if (index == omitted) {
            ::new (static_cast<void*>(output + index)) Member{key, {}};
        } else if (deferred && member.value_.HasPayload()) {
            ::new (static_cast<void*>(output + index)) Member{key, {}};
            *deferred = true;
        } else {
            ::new (static_cast<void*>(output + index)) Member{key, member.value_};
        }
        keyBytes += key.size();
    }
    copy->size_ = size_;
    return copy;
}

/**
 * @brief Construct the first entry of an incrementally grown object.
 * @param entry Input key and value.
 * @return New object allocation with one live member.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Payload* Payload::StartObject(Member& entry) {
    auto [payload, keyBytes] = AllocateGrowingObject(1, 0, entry.key_.size());
    if (!entry.key_.empty()) {
        std::memcpy(keyBytes, entry.key_.data(), entry.key_.size());
    }
    const std::string_view key(keyBytes, entry.key_.size());
    ::new (static_cast<void*>(payload->Members())) Member{key, std::move(entry.value_)};
    payload->size_ = 1;
    payload->SetObjectKeyBytes(key.size());
    return payload;
}

/**
 * @brief Append a key without moving existing object entries or rebuilding its index.
 * @param entry Absent key and value to move if storage is available.
 * @param hash Key hash from the preceding lookup.
 * @param slot Empty bucket from the preceding lookup.
 * @return True when a member and its key were appended.
 */
bool Payload::TryAppendMember(Member& entry, std::uint32_t hash, std::uint32_t slot) noexcept {
    const auto buckets  = BucketCount();
    const auto capacity = ReservedMembers(buckets);
    if (size_ == capacity) {
        return false;
    }
    const auto  offset  = buckets * sizeof(std::uint32_t) + capacity * sizeof(Member);
    const auto* reserve = KeyReserve(*this);
    if (entry.key_.size() > reserve->key_capacity_ - reserve->key_size_) {
        return false;
    }

    auto* keyBytes = Data<char>() + offset + sizeof(ObjectReserve) + reserve->key_size_;
    if (!entry.key_.empty()) {
        std::memcpy(keyBytes, entry.key_.data(), entry.key_.size());
    }
    if (buckets != 0) {
        Data<std::uint32_t>()[slot] = BucketEntry(hash, size_);
    }
    std::construct_at(
        Members() + size_,
        Member{
            {keyBytes, entry.key_.size()},
            std::move(entry.value_)
    });
    SetObjectKeyBytes(reserve->key_size_ + entry.key_.size());
    ++size_;
    return true;
}

/**
 * @brief Grow an existing shape, bulk-copy its keys and relocate or retain its values.
 * @param entry Absent key and new value.
 * @param movable True when the source owns its member slots exclusively.
 * @param hash Key hash computed by the original indexed lookup.
 * @param slot Empty bucket discovered by the original indexed lookup.
 * @return Owned allocation containing the old entries followed by the new one.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Payload* Payload::GrowObject(Member& entry, bool movable, std::uint32_t hash, std::uint32_t slot) {
    if (size_ == kMaxMembers) {
        Fail<std::length_error>("Val object has too many members");
    }
    const auto count      = size_ + 1;
    const auto oldBuckets = BucketCount();
    const auto preferred  = ObjectBuckets(count);
    const auto buckets =
        oldBuckets != 0 && oldBuckets <= preferred && count <= ReservedMembers(oldBuckets)
            ? oldBuckets
            : preferred;
    const auto oldKeyBytes  = ObjectKeyBytes();
    const auto keySize      = PackedSize(entry.key_.size(), 1, oldKeyBytes);
    auto [result, keyBytes] = AllocateGrowingObject(count, buckets, keySize);
    auto* input             = Members();
    auto* output            = result->Members();

    if (oldKeyBytes != 0) {
        std::memcpy(keyBytes, input[0].key_.data(), oldKeyBytes);
    }
    // Capture the new key before moving any source value it may borrow from.
    auto* newKey = keyBytes + oldKeyBytes;
    if (!entry.key_.empty()) {
        std::memcpy(newKey, entry.key_.data(), entry.key_.size());
    }

    if (buckets != 0) {
        auto* index = result->Data<std::uint32_t>();
        if (buckets == oldBuckets) {
            std::memcpy(index, Data<std::uint32_t>(), buckets * sizeof(std::uint32_t));
        } else {
            // The source already has unique keys. A resize only needs empty-slot probes.
            std::uninitialized_value_construct_n(index, buckets);
            for (std::size_t memberIndex = 0; memberIndex < size_; ++memberIndex) {
                const auto mixed                  = HashKey(input[memberIndex].key_);
                index[result->EmptyBucket(mixed)] = result->BucketEntry(mixed, memberIndex);
            }
            if (oldBuckets == 0) {
                hash = HashKey(entry.key_);
            }
            slot = result->EmptyBucket(hash);
        }
        index[slot] = result->BucketEntry(hash, size_);
    }

    for (std::size_t index = 0; index < size_; ++index) {
        const std::string_view key(keyBytes, input[index].key_.size());
        if (movable && input[index].value_.HasPayload()) {
            ::new (static_cast<void*>(output + index)) Member{key, std::move(input[index].value_)};
        } else {
            ::new (static_cast<void*>(output + index)) Member{key, input[index].value_};
        }
        keyBytes += key.size();
    }
    const std::string_view key(newKey, entry.key_.size());
    ::new (static_cast<void*>(output + size_)) Member{key, std::move(entry.value_)};
    result->size_ = count;
    result->SetObjectKeyBytes(keySize);
    return result;
}

/**
 * @brief Replace source indices after the input's borrowed keys are no longer needed.
 * @param input Mutable input with the values to move.
 */
void Payload::MoveObjectValues(std::span<Member> input) noexcept {
    auto* output = Members();
    for (std::size_t index = 0; index < size_; ++index) {
        auto& value  = output[index].value_;
        auto& source = input[static_cast<std::size_t>(value.data_.unsigned_)].value_;
        // The destination holds an inline index, so it has no reference to release.
        value.data_      = source.data_;
        value.type_      = source.type_;
        value.text_size_ = source.text_size_;
        value.read_only_ = source.read_only_;
        if (source.HasPayload()) {
            source.Clear();
        }
    }
}

namespace {

/**
 * @brief Pack bulk input in insertion order, with the last value winning for duplicate keys.
 * @tparam Fallible True to report failures through the result and status.
 * @tparam MemberType Const for borrowed members or mutable for consumed members.
 * @param members Input members, possibly containing duplicate keys.
 * @param exceedsLimit Size failure output required in the fallible path.
 * @return Owned allocation or nullptr for an empty object.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
template <bool Fallible = false, class MemberType>
Payload* PackObjectInput(std::span<MemberType> members, bool* exceedsLimit = nullptr) noexcept(
    Fallible) {
    if (members.empty()) {
        return nullptr;
    }
    if (members.size() > kMaxMembers) {
        if constexpr (Fallible) {
            *exceedsLimit = true;
            return nullptr;
        } else {
            Fail<std::length_error>("Val object has too many members");
        }
    }

    const auto buckets = ObjectBuckets(members.size());
    // A key's bytes follow the bucket table and the full member range in one allocation.
    constexpr auto maxTail = (std::numeric_limits<std::size_t>::max)() - sizeof(Payload);
    if (buckets > maxTail / sizeof(std::uint32_t) ||
        members.size() > (maxTail - buckets * sizeof(std::uint32_t)) / sizeof(Member)) {
        if constexpr (Fallible) {
            *exceedsLimit = true;
            return nullptr;
        } else {
            Fail<std::length_error>("Val payload is too large");
        }
    }
    const auto  keyOffset = buckets * sizeof(std::uint32_t) + members.size() * sizeof(Member);
    const auto  maxKeys   = maxTail - keyOffset;
    std::size_t keySize   = 0;
    for (const auto& member : members) {
        if (member.key_.size() > maxKeys - keySize) {
            if constexpr (Fallible) {
                *exceedsLimit = true;
                return nullptr;
            } else {
                Fail<std::length_error>("Val payload is too large");
            }
        }
        keySize += member.key_.size();
    }

    Payload* payload;
    if constexpr (Fallible) {
        payload = Payload::TryAllocate(Type::OBJECT, keyOffset + keySize);
        if (!payload) {
            return nullptr;
        }
    } else {
        payload = Payload::Allocate(Type::OBJECT, keyOffset + keySize);
    }
    if (buckets != 0) {
        payload->bucket_mask_ = static_cast<std::uint32_t>(buckets - 1);
        std::uninitialized_value_construct_n(payload->Data<std::uint32_t>(), buckets);
    }

    auto*       output       = payload->Members();
    auto*       keyBytes     = payload->Data<char>() + keyOffset;
    std::size_t usedKeyBytes = 0;
    for (const auto& member : members) {
        const auto key      = member.key_;
        Member*    previous = nullptr;
        if (buckets == 0) {
            previous = payload->FindLinear(key);
        } else {
            const auto hash   = Payload::HashKey(key);
            auto&      bucket = payload->Data<std::uint32_t>()[payload->Probe(key, hash)];
            if (bucket == 0) {
                bucket = payload->BucketEntry(hash, payload->size_);
            } else {
                previous = output + (bucket & payload->bucket_mask_) - 1;
            }
        }

        if (previous) {
            if constexpr (std::is_const_v<MemberType>) {
                previous->value_ = member.value_;
            } else {
                previous->value_ = Value(static_cast<std::size_t>(&member - members.data()));
            }
            continue;
        }
        if (!key.empty()) {
            std::memcpy(keyBytes + usedKeyBytes, key.data(), key.size());
        }
        const std::string_view storedKey(keyBytes + usedKeyBytes, key.size());
        if constexpr (std::is_const_v<MemberType>) {
            ::new (static_cast<void*>(output + payload->size_)) Member{storedKey, member.value_};
        } else {
            ::new (static_cast<void*>(output + payload->size_))
                Member{storedKey, Value(static_cast<std::size_t>(&member - members.data()))};
        }
        ++payload->size_;
        usedKeyBytes += key.size();
    }
    payload->SetObjectKeyBytes(usedKeyBytes);
    if constexpr (!std::is_const_v<MemberType>) {
        // Keep every source value alive until key copying and duplicate detection are complete.
        payload->MoveObjectValues(members);
    }
    return payload;
}

}  // namespace

/**
 * @brief Pack a borrowed object and retain the values selected by its keys.
 * @param members Source of keys and values.
 * @return Owned packed object payload or nullptr for empty input.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Payload* PackObject(std::span<const Member> members) {
    return PackObjectInput(members);
}

/**
 * @brief Pack an object's members without retaining the values selected by its keys.
 * @param members Source whose winning values move once key processing succeeds.
 * @return Owned packed object payload or nullptr for empty input.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
Payload* PackMovedObject(std::span<Member> members) {
    return PackObjectInput(members);
}

Payload* TryPackMovedObject(std::span<Member> members, bool& exceedsLimit) noexcept {
    exceedsLimit = false;
    return PackObjectInput<true>(members, &exceedsLimit);
}

}  // namespace XOS::Val::Detail

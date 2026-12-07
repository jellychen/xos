/**
 * @file payload.h
 * @brief Defines the header and layout of a single packed allocation.
 */

#ifndef COMPONENTS_VAL_PAYLOAD_H
#define COMPONENTS_VAL_PAYLOAD_H

#include "value.h"

#include "buffer-owner.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <utility>

namespace XOS::Val::Detail {

/**
 * @brief Report a construction failure on exception-enabled and exception-free targets.
 * @tparam Error Standard exception type to report when exception handling is enabled.
 * @param message Complete description of the failure.
 */
template <class Error>
[[noreturn]] void Fail(const char* message) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    throw Error(message);
#else
    std::fputs(message, stderr);
    std::fputc('\n', stderr);
    std::abort();
#endif
}

/**
 * @brief Header followed by text, binary data, array items, or an object index and members.
 */
struct alignas(Member) alignas(std::string) alignas(std::vector<Value>) alignas(
    BufferOwner) Payload {
    /**
     * @brief Counts live handles and becomes a work-list link after the final release.
     */
    union {
        /** @brief Number of handles retaining this payload. */
        std::atomic<std::size_t> references_{1};
        /** @brief Next payload pending destruction after all references are gone. */
        Payload* next_;
    };

    /** @brief Number of initialized array items, members, or bytes. */
    std::size_t size_ = 0;

    /**
     * @brief Object index layout or capacity available for appending array elements.
     */
    union {
        /** @brief Power-of-two bucket count minus one, or zero when no index is stored. */
        std::uint32_t bucket_mask_ = 0;
        /** @brief Number of uninitialized slots after the current array elements. */
        std::uint32_t spare_items_;
    };

    /** @brief Kind of trailing storage, needed after the last handle is gone. */
    Type type_ = Type::NULL_VALUE;

    /**
     * @brief Extra layout bit for a container or string, selected by type_.
     */
    union {
        /** @brief Object has reserved member slots and a growable key region. */
        bool has_object_reserve_ = false;
        /** @brief String stores a moved std::string in place of packed character bytes. */
        bool has_owned_text_;
        /** @brief Array stores a moved vector in place of packed elements. */
        bool has_owned_array_;
        /** @brief Buffer stores a moved vector in place of packed bytes. */
        bool has_owned_buffer_;
    };

    /** @brief Total used key bytes or the maximum 16-bit value when a wider count is needed. */
    std::uint16_t object_key_bytes_ = 0;

    /**
     * @brief Allocate the header and trailing storage as a single block.
     * @param type Kind of trailing storage.
     * @param bytes Size of the trailing storage.
     * @return Header with one reference and no initialized entries.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::length_error If the total byte size cannot be represented.
     */
    [[nodiscard]] static Payload* Allocate(Type type, std::size_t bytes);

    /**
     * @brief Allocate packed storage without throwing.
     * @param type Kind of trailing storage.
     * @param bytes Size of the trailing storage.
     * @return Initialized header, or nullptr on overflow or allocation failure.
     */
    [[nodiscard]] static Payload* TryAllocate(Type type, std::size_t bytes) noexcept;

    /**
     * @brief Drop a reference and queue the block when it can be destroyed.
     * @param pending Head of the current destruction work list.
     */
    void Drop(Payload*& pending) noexcept {
        if (references_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            // Only the final owner can access this union after changing its active member.
            next_   = pending;
            pending = this;
        }
    }

    /**
     * @brief Free the block after its trailing objects have been destroyed.
     */
    void Deallocate() noexcept;

    /**
     * @brief Access packed storage after the header.
     * @tparam T Type occupying the start of the trailing storage.
     * @return Pointer to the start of the trailing storage.
     */
    template <class T>
    [[nodiscard]] T* Data() noexcept {
        return const_cast<T*>(static_cast<const Payload*>(this)->Data<T>());
    }

    /**
     * @brief Borrow the packed storage after the header.
     * @tparam T Type occupying the start of the trailing storage.
     * @return Pointer to the start of the trailing storage.
     */
    template <class T>
    [[nodiscard]] const T* Data() const noexcept {
        return reinterpret_cast<const T*>(
            reinterpret_cast<const std::byte*>(this) + sizeof(Payload));
    }

    /**
     * @brief Access an array's contiguous elements.
     * @return Beginning of the live array elements.
     */
    [[nodiscard]] Value* Elements() noexcept {
        return const_cast<Value*>(static_cast<const Payload*>(this)->Elements());
    }

    /**
     * @brief Borrow an array's contiguous elements.
     * @return Beginning of the live array elements.
     */
    [[nodiscard]] const Value* Elements() const noexcept {
        return has_owned_array_ ? Data<std::vector<Value>>()->data() : Data<Value>();
    }

    /**
     * @brief Access the object members following any buckets.
     * @return Beginning of the contiguous members.
     */
    [[nodiscard]] Member* Members() noexcept {
        return const_cast<Member*>(static_cast<const Payload*>(this)->Members());
    }

    /**
     * @brief Borrow the object members following any buckets.
     * @return Beginning of the contiguous members.
     */
    [[nodiscard]] const Member* Members() const noexcept {
        return reinterpret_cast<const Member*>(
            Data<std::byte>() + BucketCount() * sizeof(std::uint32_t));
    }

    /**
     * @brief Read the number of buckets stored for this object.
     * @return Bucket count or zero for a small object.
     */
    [[nodiscard]] std::size_t BucketCount() const noexcept {
        return bucket_mask_ == 0 ? 0 : std::size_t{bucket_mask_} + 1;
    }

    /**
     * @brief Copy an object index and key bytes together with its member slots.
     * @param deferred When non-null, leave heap-backed children null and set this flag if
     *                 any of those children need a later deep copy.
     * @param omitted Index of an entry whose value will be replaced, or the maximum size.
     * @return Independently owned object allocation with one reference.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Payload* CopyObject(
        bool*       deferred = nullptr,
        std::size_t omitted  = (std::numeric_limits<std::size_t>::max)()) const;

    /**
     * @brief Read the length of the contiguous key region occupied by live members.
     * @return Number of bytes used by keys.
     */
    [[nodiscard]] std::size_t ObjectKeyBytes() const noexcept;

    /**
     * @brief Replace temporary source indices with the corresponding moved member values.
     * @param input Prepared input whose keys have already been packed.
     */
    void MoveObjectValues(std::span<Member> input) noexcept;

    /**
     * @brief Update the inline key length and the wider count when reserve metadata is present.
     * @param bytes Number of bytes used by all live keys.
     */
    void SetObjectKeyBytes(std::size_t bytes) noexcept;

    /**
     * @brief Start a growing object with its first entry.
     * @param entry Key and value for the first member.
     * @return New object allocation.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Payload* StartObject(Member& entry);

    /**
     * @brief Allocate a larger object and append an absent key, retaining or moving existing
     * values.
     * @param entry New key and value, which may borrow from the source.
     * @param movable Whether the source values can be moved after allocation.
     * @param hash Key hash from the preceding lookup when the source had an index.
     * @param slot Empty bucket from the preceding lookup when the source had an index.
     * @return New object allocation with one reference.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] Payload*
    GrowObject(Member& entry, bool movable, std::uint32_t hash, std::uint32_t slot);

    /**
     * @brief Insert an absent key into a uniquely owned object with reserved storage.
     * @param entry New key and value. The value is moved only on success.
     * @param hash Key hash from the preceding lookup, or zero for a small object.
     * @param slot Empty bucket found by the preceding lookup, or zero for a small object.
     * @return True if both a member slot and key bytes were available.
     */
    [[nodiscard]] bool
    TryAppendMember(Member& entry, std::uint32_t hash, std::uint32_t slot) noexcept;

    /**
     * @brief Load all bytes of a four- to eight-byte key without an alignment assumption.
     * @param key Key with at least four and at most eight bytes.
     * @return Combined head and tail for comparisons with keys of the same length.
     */
    [[nodiscard]] static std::uint64_t ShortKey(std::string_view key) noexcept {
        std::uint32_t first;
        std::uint32_t last;
        std::memcpy(&first, key.data(), sizeof(first));
        std::memcpy(&last, key.data() + key.size() - sizeof(last), sizeof(last));
        return (std::uint64_t{first} << 32) | last;
    }

    /**
     * @brief Hash typical short field names without calling a general string hash.
     * @param key Exact key bytes.
     * @return A mixed hash for the packed index.
     */
    [[nodiscard]] static std::uint32_t HashKey(std::string_view key) noexcept {
        if (key.size() >= 4 && key.size() <= 8) {
            const auto word  = ShortKey(key);
            const auto mixed = (word ^ (word >> 29) ^ (key.size() * 0x9e3779b97f4a7c15ULL)) *
                               0xbf58476d1ce4e5b9ULL;
            return static_cast<std::uint32_t>(mixed ^ (mixed >> 32));
        }
        return static_cast<std::uint32_t>(std::hash<std::string_view>{}(key));
    }

    /**
     * @brief Encode a one-based member index and the high hash bits.
     * @param hash Mixed key hash.
     * @param index Zero-based member index.
     * @return Nonzero bucket entry.
     */
    [[nodiscard]] std::uint32_t BucketEntry(std::uint32_t hash, std::size_t index) const noexcept {
        return (hash & ~bucket_mask_) | static_cast<std::uint32_t>(index + 1);
    }

    /**
     * @brief Find an empty bucket for a key already known to be absent.
     * @param hash Mixed key hash.
     * @return Unoccupied slot in the existing index.
     */
    [[nodiscard]] std::uint32_t EmptyBucket(std::uint32_t hash) noexcept {
        const auto* buckets = Data<std::uint32_t>();
        auto        slot    = hash & bucket_mask_;
        while (buckets[slot] != 0) {
            slot = (slot + 1) & bucket_mask_;
        }
        return slot;
    }

    /**
     * @brief Find an existing member or an empty insertion bucket.
     * @param key Exact key bytes.
     * @param hash Mixed key hash.
     * @return Bucket index. The caller must have allocated an index.
     */
    [[nodiscard]] std::uint32_t Probe(std::string_view key, std::uint32_t hash) noexcept {
        const auto* buckets = Data<std::uint32_t>();
        const auto* members = Members();
        const auto  tag     = hash & ~bucket_mask_;
        auto        slot    = hash & bucket_mask_;

        // Check the high hash bits before touching the separately stored key.
        while (const auto entry = buckets[slot]) {
            if ((entry & ~bucket_mask_) == tag && members[(entry & bucket_mask_) - 1].key_ == key) {
                break;
            }
            slot = (slot + 1) & bucket_mask_;
        }
        return slot;
    }

    /**
     * @brief Find an existing member in a small unindexed object.
     * @param key Exact key bytes.
     * @return Borrowed matching member or nullptr.
     */
    [[nodiscard]] Member* FindLinear(std::string_view key) noexcept {
        auto* members = Members();
        if (key.size() >= 4 && key.size() <= 8) {
            const auto word = ShortKey(key);
            for (std::size_t index = 0; index < size_; ++index) {
                const auto candidate = members[index].key_;
                if (candidate.size() == key.size() && ShortKey(candidate) == word) {
                    return members + index;
                }
            }
            return nullptr;
        }
        for (std::size_t index = 0; index < size_; ++index) {
            if (members[index].key_ == key) {
                return members + index;
            }
        }
        return nullptr;
    }

    /**
     * @brief Find the entry associated with an exact object key.
     * @param key Case-sensitive key bytes.
     * @return Borrowed entry or nullptr.
     */
    [[nodiscard]] Member* FindMember(std::string_view key) noexcept {
        std::uint32_t hash = 0;
        std::uint32_t slot = 0;
        return FindMember(key, hash, slot);
    }

    /**
     * @brief Find an entry and keep the probe result available for an in-place insert.
     * @param key Case-sensitive key bytes.
     * @param hash Output hash if the object has an index.
     * @param slot Output matching or empty bucket if the object has an index.
     * @return Borrowed entry or nullptr.
     */
    [[nodiscard]] Member*
    FindMember(std::string_view key, std::uint32_t& hash, std::uint32_t& slot) noexcept {
        if (bucket_mask_ == 0) {
            return FindLinear(key);
        }
        hash             = HashKey(key);
        slot             = Probe(key, hash);
        const auto index = Data<std::uint32_t>()[slot] & bucket_mask_;
        return index == 0 ? nullptr : Members() + (index - 1);
    }
};

/**
 * @brief Compute a checked packed byte count.
 * @param count Number of entries.
 * @param stride Bytes per entry.
 * @param extra Additional byte count.
 * @return Total packed byte count.
 * @throws std::length_error If the total byte size cannot be represented.
 */
[[nodiscard]] std::size_t PackedSize(std::size_t count, std::size_t stride, std::size_t extra = 0);

/**
 * @brief Allocate packed object storage and copy keys.
 * @param members Input members to pack.
 * @return Header with one reference or nullptr for an empty input.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
[[nodiscard]] Payload* PackObject(std::span<const Member> members);

/**
 * @brief Pack all keys, then move the winning values into the resulting object.
 * @param members Mutable input members, unchanged if allocating the packed object fails.
 * @return Header with one reference or nullptr for an empty input.
 * @throws std::bad_alloc If storage cannot be allocated.
 * @throws std::length_error If the packed size cannot be represented.
 */
[[nodiscard]] Payload* PackMovedObject(std::span<Member> members);

/**
 * @brief Pack a nonempty decoded object with ordinary allocation failure reporting.
 * @param members Decoded members, moved only after allocation succeeds.
 * @param exceedsLimit Set when the packed layout exceeds the address space.
 * @return Owned payload, or nullptr on unrepresentable storage or allocation failure.
 */
[[nodiscard]] Payload* TryPackMovedObject(std::span<Member> members, bool& exceedsLimit) noexcept;

}  // namespace XOS::Val::Detail

#endif  // COMPONENTS_VAL_PAYLOAD_H

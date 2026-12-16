/**
 * @file tree.h
 * @brief Ordered binary metadata index with allocation-free statement rollback.
 */

#ifndef STRATA_FS_METADATA_TREE_H
#define STRATA_FS_METADATA_TREE_H

#include "../database/record.h"

#include <array>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief One immutable key/value pair in the bounded arena, followed by its key and value.
 */
struct Entry {
    /**
     * @brief AVL children and the previous entry replaced by this mutation.
     */
    Entry* left_  = nullptr;
    Entry* right_ = nullptr;
    Entry* prior_ = nullptr;

    /**
     * @brief Reverse chronological mutation chain, only used inside the writer.
     */
    Entry* previous_ = nullptr;

    /**
     * @brief Bounded field lengths in bytes and subtree height including this entry.
     */
    std::uint16_t key_ = 0, value_ = 0;
    unsigned char height_ = 1;

    /**
     * @brief A tombstone hides older values until commit. Only current entries are emitted.
     */
    bool removed_ = false, current_ = true;

    /**
     * @brief Borrow this entry's binary key until replacement, rollback or close.
     * @return Nonempty key bytes.
     */
    View Key() const noexcept {
        return {reinterpret_cast<const char*>(this + 1), key_};
    }

    /**
     * @brief Borrow the immutable value bytes for the lifetime of the entry.
     * @return Possibly empty value.
     */
    View Value() const noexcept {
        return {Key().data() + key_, value_};
    }

    /**
     * @brief Measure this entry's contribution to a full checkpoint.
     * @return Encoded record size including deletion markers.
     */
    Number Size() const noexcept {
        return 4 + key_ + value_;
    }
};

/**
 * @brief Volume-local AVL tree. The owning engine serializes every operation.
 */
class Tree {
public:

    /**
     * @brief Initialize an empty index with no writer.
     */
    Tree() = default;

    /**
     * @brief Prevent duplicating ownership of tree links.
     * @param other Original owner.
     */
    Tree(const Tree& other) = delete;

    /**
     * @brief Prevent replacing the owner of a live mutation chain.
     * @param other Original owner.
     */
    Tree& operator=(const Tree& other) = delete;

    /**
     * @brief Drop all rows after their immutable replacement is written or on reload.
     */
    void Clear() noexcept {
        root_ = head_ = nullptr;
        depth_ = used_ = bytes_ = 0;
    }

    /**
     * @brief Resolve exact matches or inclusive/exclusive neighbors, including tombstones.
     * @param key Ordered binary probe.
     * @param direction Zero for exact, signed one for inclusive, two for exclusive.
     * @return Borrowed visible entry or null when absent.
     */
    [[nodiscard]] const Entry* Find(View key, int direction) noexcept;

    /**
     * @brief Apply a new immutable value or a tombstone.
     * @param key Nonempty binary key.
     * @param value Borrowed bytes copied into the entry.
     * @param remove True to erase the key.
     * @param replay True when no undo link is needed.
     * @return SQLite-compatible status. Allocation failure leaves the tree unchanged.
     */
    [[nodiscard]] int Set(View key, View value, bool remove, bool replay = false) noexcept;

    /**
     * @brief Restore the exact tree contents at a transaction or statement boundary.
     * @param mark Previous head of the undo chain or null for full rollback.
     */
    void Undo(Entry* mark) noexcept;

    /**
     * @brief Forget undo history while retaining tombstones that mask older disk pages.
     */
    void Commit() noexcept {
        head_  = nullptr;
        depth_ = 0;
    }

    /**
     * @brief Bytes used by rows and undo links, including replaced entries until rollover.
     */
    unsigned used_ = 0;

    /**
     * @brief Head of the pending operations, also used as a statement boundary.
     */
    Entry* head_ = nullptr;

    /**
     * @brief Serialized visible records including tombstones excluding padding and log frame
     * headers.
     */
    Number bytes_ = 0;

private:

    /**
     * @brief Fixed arena for journal replay and pending writes. Leave room for statement undo.
     */
    alignas(Entry) std::array<unsigned char, 28U << 20> arena_;

    /**
     * @brief Root of the current visible tree including pending tombstones.
     */
    Entry* root_ = nullptr;

    /**
     * @brief Pending ascending successors. Even an AVL tree of 2^64 entries
     * has height below 96. A mutation or nested seek invalidates the path.
     */
    std::array<Entry*, 96> path_;
    unsigned               depth_ = 0;
};

}

#endif

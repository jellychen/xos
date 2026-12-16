/**
 * @file tree.cc
 * @brief Maintain an ordered working set and restore old entries without allocating.
 */

#include "tree.h"

#include <algorithm>
#include <new>

namespace XOS::Strata::Detail::Metadata {

namespace {

/**
 * @brief Compute the stored subtree height, treating null as zero.
 * @param root Subtree to inspect.
 * @return Height in nodes.
 */
int Height(const Entry* root) noexcept {
    return root ? root->height_ : 0;
}

/**
 * @brief Repair the cached height after moving child links.
 * @param root Nonempty subtree.
 * @return Updated root.
 */
Entry* Update(Entry* root) noexcept {
    root->height_ =
        static_cast<unsigned char>(1 + std::max(Height(root->left_), Height(root->right_)));
    return root;
}

/**
 * @brief Rotate one subtree toward its shorter side.
 * @param root Nonempty subtree.
 * @param left True for a left rotation.
 * @return New subtree root with repaired heights.
 */
Entry* Rotate(Entry* root, bool left) noexcept {
    auto*& branch = left ? root->right_ : root->left_;
    auto*  next   = branch;
    auto*& inner  = left ? next->left_ : next->right_;
    branch        = inner;
    inner         = Update(root);
    return Update(next);
}

/**
 * @brief Bound the height difference after insertion or removal.
 * @param root Modified nonempty subtree.
 * @return Balanced subtree root.
 */
Entry* Balance(Entry* root) noexcept {
    auto delta = Height(root->left_) - Height(root->right_);
    if (delta > 1) {
        auto* child = root->left_;
        if (Height(child->right_) > Height(child->left_)) {
            root->left_ = Rotate(child, true);
        }
        return Rotate(root, false);
    }
    if (delta < -1) {
        auto* child = root->right_;
        if (Height(child->left_) > Height(child->right_)) {
            root->right_ = Rotate(child, false);
        }
        return Rotate(root, true);
    }
    return Update(root);
}

/**
 * @brief Insert or replace without changing the bytes of any existing entry.
 * @param root Current subtree.
 * @param next Detached replacement.
 * @param old Receives the displaced entry on a match.
 * @return Updated subtree.
 */
Entry* Install(Entry* root, Entry* next, Entry*& old) noexcept {
    if (!root) {
        next->left_ = next->right_ = nullptr;
        next->height_              = 1;
        return next;
    }
    const auto order = next->Key().compare(root->Key());
    if (!order) {
        old           = root;
        old->current_ = false;
        next->left_   = root->left_;
        next->right_  = root->right_;
        next->height_ = root->height_;
        return next;
    }
    auto*& child = order < 0 ? root->left_ : root->right_;
    child        = Install(child, next, old);
    return old ? root : Balance(root);
}

/**
 * @brief Detach the smallest key for a two-child deletion.
 * @param root Nonempty subtree.
 * @param first Receives the detached entry.
 * @return Remaining subtree.
 */
Entry* Extract(Entry* root, Entry*& first) noexcept {
    if (!root->left_) {
        first = root;
        return root->right_;
    }
    root->left_ = Extract(root->left_, first);
    return Balance(root);
}

/**
 * @brief Unlink a known visible node without copying keys or payloads.
 * @param root Subtree containing the target.
 * @param target Exact current entry.
 * @return Remaining subtree.
 */
Entry* Remove(Entry* root, const Entry* target) noexcept {
    if (root != target) {
        auto*& child = target->Key() < root->Key() ? root->left_ : root->right_;
        child        = Remove(child, target);
        return Balance(root);
    }
    if (!root->left_ || !root->right_) {
        return root->left_ ? root->left_ : root->right_;
    }
    Entry* first  = nullptr;
    auto*  right  = Extract(root->right_, first);
    first->left_  = root->left_;
    first->right_ = right;
    return Balance(first);
}

}

/**
 * @brief Seek an exact record or the nearest neighbor, including a delete marker.
 * @param key Ordered binary probe.
 * @param direction Signed inclusive or strict direction, zero for exact.
 * @return Matched live entry or null.
 */
const Entry* Tree::Find(View key, int direction) noexcept {
    /*
     * A sequential scan reuses the ordered path, so each child link is
     * followed at most once until a nested operation invalidates the cursor.
     */
    if (direction > 0) {
        if (direction != 3 || !depth_) {
            depth_     = 0;
            auto* node = root_;
            while (node) {
                const auto order = key.compare(node->Key());
                if (order < 0 || (!order && direction == 1)) {
                    path_[depth_++] = node;
                    node            = node->left_;
                } else {
                    node = node->right_;
                }
            }
        }
        while (depth_) {
            auto* item = path_[--depth_];
            for (auto* node = item->right_; node; node = node->left_) {
                path_[depth_++] = node;
            }
            return item;
        }
        return nullptr;
    }

    depth_              = 0;
    const Entry* result = nullptr;
    auto*        node   = root_;
    while (node) {
        const auto order = key.compare(node->Key());
        if (!order && direction >= -1) {
            return node;
        }
        if (order > 0 && direction < 0) {
            result = node;
        }
        node = order <= 0 ? node->left_ : node->right_;
    }
    return result;
}

/**
 * @brief Stage one mutation or apply an already verified log record.
 * @param key Ordered binary key.
 * @param value Immutable bytes copied together with the key.
 * @param remove True to install a deletion.
 * @param replay True to skip undo bookkeeping during recovery.
 * @return Storage result code.
 */
int Tree::Set(View key, View value, bool remove, bool replay) noexcept {
    constexpr std::size_t kLimit = STRATA_RECORD_MAX - 12;
    if (key.empty() || key.size() > kLimit || value.size() > kLimit - key.size()) {
        return SQLITE_TOOBIG;
    }
    depth_ = 0;
    /*
     * No heap calls on the mutation path. A spill or rollback recycles the
     * whole arena without keeping a second copy of the index in memory.
     */
    const auto bytes = sizeof(Entry) + key.size() + value.size();
    const auto size  = (bytes + alignof(Entry) - 1) & ~(alignof(Entry) - 1);
    if (size > arena_.size() - used_) {
        return SQLITE_NOMEM;
    }
    auto* next = new (arena_.data() + used_) Entry{};
    used_ += static_cast<unsigned>(size);
    next->key_     = static_cast<std::uint16_t>(key.size());
    next->value_   = static_cast<std::uint16_t>(value.size());
    next->removed_ = remove;
    auto* output   = reinterpret_cast<char*>(next + 1);
    std::memcpy(output, key.data(), key.size());
    if (!value.empty()) {
        std::memcpy(output + key.size(), value.data(), value.size());
    }
    Entry* old = nullptr;
    root_      = Install(root_, next, old);
    bytes_ += next->Size() - (old ? old->Size() : 0);
    if (!replay) {
        next->prior_    = old;
        next->previous_ = head_;
        head_           = next;
    }
    return SQLITE_OK;
}

/**
 * @brief Roll back newest mutations first, including repeated updates to a single key.
 * @param mark Undo boundary saved before the operation, null to restore the committed tree.
 */
void Tree::Undo(Entry* mark) noexcept {
    depth_ = 0;
    while (head_ != mark) {
        auto* item = head_;
        head_      = item->previous_;
        bytes_ -= item->Size();
        if (auto* old = item->prior_) {
            Entry* unused = nullptr;
            old->current_ = true;
            root_         = Install(root_, old, unused);
            bytes_ += old->Size();
        } else {
            root_ = Remove(root_, item);
        }
        used_ = static_cast<unsigned>(reinterpret_cast<unsigned char*>(item) - arena_.data());
    }
}

}

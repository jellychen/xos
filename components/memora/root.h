/**
 * @file root.h
 * @brief Intrusive roots for allocation-free handle creation.
 */

#ifndef COMPONENTS_MEMORA_ROOT_H
#define COMPONENTS_MEMORA_ROOT_H

#include "cell.h"

namespace XOS::Memora::Detail {

/**
 * @brief Circular, non-owning list entry. The sentinel has a null target.
 */
struct Root {
    /**
     * @brief Previous entry, next entry and nullable managed target.
     */
    Root* previous_ = this;
    Root* next_     = this;
    Cell* cell_     = nullptr;

    /**
     * @brief Creates an empty, detached list.
     */
    Root() noexcept = default;

    /**
     * @brief Disallows duplicating links.
     * @param other Existing entry.
     */
    Root(const Root& other) = delete;

    /**
     * @brief Prevents shallow replacement of list links.
     * @param other Existing entry.
     * @return Unavailable.
     */
    Root& operator=(const Root& other) = delete;

    /**
     * @brief Inserts this detached entry after a live sentinel.
     * @param head List protected by the caller.
     * @param cell Target whose lifetime is being extended.
     */
    void Link(Root& head, Cell* cell) noexcept {
        previous_        = &head;
        next_            = head.next_;
        next_->previous_ = this;
        head.next_       = this;
        cell_            = cell;
    }

    /**
     * @brief Removes the entry even when a weak target was already cleared.
     */
    void Unlink() noexcept {
        previous_->next_ = next_;
        next_->previous_ = previous_;
        previous_        = this;
        next_            = this;
        cell_            = nullptr;
    }
};

}

#endif

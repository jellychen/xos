/**
 * @file ir-arena.cc
 * @brief Reuses AST allocation pages and batches destruction at request boundaries.
 */

#include "ir-arena.h"
#include "ir-arena-cleanup-block.h"
#include "ir-arena-page.h"
#include "ir-constant-union.h"
#include <algorithm>
#include <limits>

namespace GLSL {

/**
 * @brief Destroys live payloads and frees every retained page.
 */
IrArena::~IrArena() {
    Release();
}

/**
 * @brief Destroys external payloads before reclaiming any bytes that they can reference.
 */
void IrArena::Reset() noexcept {
    while (auto* block = cleanup_) {
        const auto entry = block->entries_[--block->size_];
        if (block->size_ == 0) {
            cleanup_ = block->previous_;
        }
        entry.destroy_(entry.address_);
    }

    page_ = head_;
    used_ = 0;
}

/**
 * @brief Releases all pages after running the destructors of live arena objects.
 */
void IrArena::Release() noexcept {
    Reset();
    while (head_ != nullptr) {
        auto* next = head_->next_;
        ::operator delete(head_);
        head_ = next;
    }
    page_       = nullptr;
    page_count_ = 0;
}

/**
 * @brief Retains component storage and registers cleanup for an owning array handle.
 * @param type Result type containing borrowed metadata.
 * @param values Existing component range or shared array.
 * @return Stable typed constant.
 */
IrConstantUnion* IrArena::MakeConstant(const IrType& type, const IrConstantArray& values) {
    if (values.values_ != nullptr) {
        return Make<IrConstantUnion>(values, type);
    }

    static_assert(std::is_trivially_destructible_v<IrType>);
    // The const array handle cannot acquire ownership after construction.
    auto* storage = Allocate(sizeof(IrConstantUnion), alignof(IrConstantUnion));
    return ::new (storage) IrConstantUnion(values, type);
}

/**
 * @brief Allocates one block for the node and its non-owning component range.
 * @param type Result type containing borrowed metadata.
 * @param values Source components to copy.
 * @param count Number of initialized source components.
 * @return Stable typed constant whose payload is reclaimed with the node.
 */
IrConstantUnion*
IrArena::MakeConstant(const IrType& type, const IrConstant* values, std::size_t count) {
    static_assert(std::is_trivially_destructible_v<IrType>);
    static_assert(std::is_trivially_copyable_v<IrConstant>);
    constexpr auto alignment = std::max(alignof(IrConstantUnion), alignof(IrConstant));
    constexpr auto padding   = alignof(IrConstant) - 1;
    constexpr auto offset    = (sizeof(IrConstantUnion) + padding) & ~padding;
    static_assert(alignment <= alignof(std::max_align_t));
    if (count > (std::numeric_limits<std::size_t>::max() - offset) / sizeof(IrConstant)) {
        throw std::bad_array_new_length();
    }

    auto* storage =
        static_cast<std::byte*>(Allocate(offset + count * sizeof(IrConstant), alignment));
    auto* components = reinterpret_cast<IrConstant*>(storage + offset);
    if (count != 0) {
        std::uninitialized_copy_n(values, count, components);
    }
    return ::new (storage) IrConstantUnion(IrConstantArray(components, count), type);
}

/**
 * @brief Serves an arena-backed container allocation from the current page.
 * @param bytes Requested capacity in bytes.
 * @param alignment Required element alignment.
 * @return Storage that remains live through the current parse.
 */
void* IrArena::do_allocate(std::size_t bytes, std::size_t alignment) {
    if (alignment > alignof(IrArenaPage)) {
        throw std::bad_alloc();
    }

    return Allocate(bytes == 0 ? 1 : bytes, alignment);
}

/**
 * @brief Defers reclamation of individual allocation ranges until Reset.
 */
void IrArena::do_deallocate(void*, std::size_t, std::size_t) {
}

/**
 * @brief Checks whether a container move can retain the same allocation owner.
 * @param other Resource from the other container.
 * @return Whether both containers use this arena.
 */
bool IrArena::do_is_equal(const std::pmr::memory_resource& other) const noexcept {
    return this == &other;
}

/**
 * @brief Fits the common allocation path in one alignment round-up and one bounds check.
 * @param bytes Number of requested bytes.
 * @param alignment Required power-of-two address alignment.
 * @return Pointer into an existing or newly allocated page.
 */
void* IrArena::Allocate(std::size_t bytes, std::size_t alignment) {
    auto offset = (used_ + alignment - 1) & ~(alignment - 1);
    if (page_ == nullptr || offset > page_->capacity_ || bytes > page_->capacity_ - offset) {
        auto** link = page_ == nullptr ? &head_ : &page_->next_;
        auto*  next = *link;

        if (next != nullptr && bytes > next->capacity_) {
            // Alternate workloads can require the same page sizes in different orders.
            auto** candidate = &next->next_;
            while (*candidate != nullptr && bytes > (*candidate)->capacity_) {
                candidate = &(*candidate)->next_;
            }
            if (*candidate != nullptr) {
                auto* reuse  = *candidate;
                *candidate   = reuse->next_;
                reuse->next_ = next;
                *link = next = reuse;
            }
        }

        if (next == nullptr || bytes > next->capacity_) {
            constexpr std::size_t first_page = 32 * 1024;
            constexpr std::size_t max_page   = 1024 * 1024;
            const auto            normal =
                page_ == nullptr ? first_page : std::min(page_->capacity_, max_page / 2) * 2;
            const auto capacity = std::max(bytes, normal);
            if (capacity > std::numeric_limits<std::size_t>::max() - sizeof(IrArenaPage)) {
                throw std::bad_alloc();
            }

            auto* storage = ::operator new(sizeof(IrArenaPage) + capacity);
            next          = ::new (storage) IrArenaPage{next, capacity};
            *link         = next;
            ++page_count_;
        }

        page_  = next;
        offset = 0;
    }

    used_ = offset + bytes;
    return reinterpret_cast<std::byte*>(page_ + 1) + offset;
}

/**
 * @brief Makes a live nontrivial object visible to Reset.
 * @param address Concrete object already constructed.
 * @param destroy Type-specific destructor.
 */
void IrArena::RegisterCleanup(void* address, void (*destroy)(void*) noexcept) {
    if (cleanup_ == nullptr || cleanup_->size_ == IrArenaCleanupBlock::CAPACITY) {
        auto* storage = Allocate(sizeof(IrArenaCleanupBlock), alignof(IrArenaCleanupBlock));
        cleanup_ = ::new (storage) IrArenaCleanupBlock(cleanup_);
    }
    cleanup_->entries_[cleanup_->size_++] = {address, destroy};
}

}

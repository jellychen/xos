/**
 * @file ring-buffers.cc
 * @brief Validated frame pins for registered I/O, including partial rollback.
 */

#include "process/ring-buffers.h"

#include "abi/syscall.h"
#include "arch/arm64/physical-pages.h"
#include "kernel/frame-allocator.h"
#include "process/io-vector.h"
#include "process/subscription-list.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One bounded chunk of a possibly unaligned multi-page vector.
 */
struct BufferPins {
    /**
     * @brief Next chunk and the exact byte interval of this vector.
     */
    BufferPins* next_;

    /**
     * @brief First registered user byte address.
     */
    uintptr_t start_;

    /**
     * @brief Exclusive end of the registered virtual range.
     */
    uintptr_t end_;

    /**
     * @brief Strong references taken in ascending virtual page order.
     */
    static constexpr unsigned kCapacity = 16;

    /**
     * @brief Number of frame references held in this chunk.
     */
    unsigned used_;

    /**
     * @brief Pinned physical pages in virtual address order.
     */
    uintptr_t frames_[kCapacity];
};

namespace {

constexpr unsigned kEntries = kUserPage / sizeof(BufferPins*);
static_assert(IoVectors::kLimit == 2 * kEntries);
constinit KernelObjectPool<BufferPins> g_chunks;
}

/**
 * @brief Validates iovec metadata once and pins writable physical frames.
 * @param owner Address space to register.
 * @param address User iovec array.
 * @param count Array length.
 * @return Zero or a negative error after rolling back all acquired references.
 */
int RingBuffers::Register(Process& owner, uintptr_t address, size_t count) noexcept {
    if (owner_) {
        return -Abi::kBusy;
    }
    if (!count || count > IoVectors::kLimit) {
        return -Abi::kInvalid;
    }
    IoVectors vectors;
    if (const int error = vectors.Import(owner.space_, address, count)) {
        return error;
    }
    owner_ = &owner;
    InsertSubscription<&RingBuffers::next_, &RingBuffers::link_>(owner.ring_buffers_, *this);
    for (unsigned i = 0; i < count; ++i) {
        const auto& range = vectors[i];
        if (!range.size_ || range.size_ > (1ull << 30)) {
            Release();
            return -Abi::kInvalid;
        }
        if (!owner.space_.Allows(range.address_, range.size_, MemoryAccess::READ_WRITE)) {
            Release();
            return -Abi::kFault;
        }
        /*
         * Charge individual pins, including aliases and both ends of an unaligned range.
         * Check before resolving copy-on-write so a rejected pin cannot consume a frame.
         */
        const auto limit = owner.limits_.memlock_.rlim_cur / kUserPage;
        const auto pages = ((range.address_ % kUserPage) + range.size_ + kUserPage - 1) / kUserPage;
        const auto charged = owner.pinned_pages_ + owner.space_.LockedPages();
        if (charged >= limit || pages > limit - charged) {
            Release();
            return -Abi::kNoMemory;
        }

        if (!owner.space_.PrepareWrite(range.address_, range.size_)) {
            Release();
            return -Abi::kNoMemory;
        }

        auto*& page = pages_[i / kEntries];
        if (!page) {
            const auto frame = ClaimKernelFrame();
            if (!frame) {
                Release();
                return -Abi::kNoMemory;
            }
            page = new (reinterpret_cast<void*>(frame)) BufferPins* [kEntries] {};
        }
        ++count_;
        BufferPins**    tail   = &page[i % kEntries];
        const uintptr_t end    = range.address_ + range.size_;
        uintptr_t       cursor = range.address_ & ~(kUserPage - 1);
        while (cursor < end) {
            auto* chunk = g_chunks.Create();
            if (!chunk) {
                Release();
                return -Abi::kNoMemory;
            }
            *tail         = chunk;
            tail          = &chunk->next_;
            chunk->start_ = range.address_;
            chunk->end_   = end;
            while (cursor < end && chunk->used_ < BufferPins::kCapacity) {
                const auto frame = owner.space_.WritableFrame(cursor);
                if (!frame) {
                    Release();
                    return -Abi::kFault;
                }
                RetainPhysicalPage(frame);
                ++owner.pinned_pages_;
                chunk->frames_[chunk->used_++] = frame;
                cursor += kUserPage;
            }
        }
    }
    return 0;
}

/**
 * @brief Rejects inherited, remapped, write-protected and out-of-range buffers.
 * @param owner Process performing I/O.
 * @param index Vector index.
 * @param address User subrange.
 * @param length Requested byte count.
 * @return True when every covered translation still matches.
 */
bool RingBuffers::Contains(const Process& owner, unsigned index, uintptr_t address, size_t length)
    const noexcept {
    if (&owner != owner_ || index >= count_) {
        return false;
    }

    auto* chunk = pages_[index / kEntries][index % kEntries];
    if (address < chunk->start_ || address > chunk->end_ || length > chunk->end_ - address) {
        return false;
    }
    if (!length) {
        return true;
    }
    size_t slot = address / kUserPage - chunk->start_ / kUserPage;
    while (slot >= BufferPins::kCapacity) {
        slot -= BufferPins::kCapacity;
        chunk = chunk->next_;
    }
    for (uintptr_t page = address & ~(kUserPage - 1); page < address + length; page += kUserPage) {
        if (slot == BufferPins::kCapacity) {
            slot  = 0;
            chunk = chunk->next_;
        }
        if (owner.space_.WritableFrame(page) != chunk->frames_[slot++]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Unlinks before releasing any pages, including incomplete registrations.
 */
void RingBuffers::Release() noexcept {
    if (owner_) {
        UnlinkSubscription<&RingBuffers::next_, &RingBuffers::link_>(*this);
    }
    while (count_) {
        const unsigned i     = --count_;
        auto*&         page  = pages_[i / kEntries];
        auto*          chunk = page[i % kEntries];
        while (chunk) {
            auto* current = chunk;
            chunk         = chunk->next_;
            owner_->pinned_pages_ -= current->used_;
            while (current->used_) {
                ReleasePhysicalPage(current->frames_[--current->used_]);
            }
            g_chunks.Destroy(*current);
        }
        if (!(i % kEntries)) {
            ReleaseKernelFrame(reinterpret_cast<uintptr_t>(page));
            page = nullptr;
        }
    }
    owner_ = nullptr;
}

}  // namespace XOS::MiniOS::Detail

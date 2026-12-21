/**
 * @file descriptor-table.cc
 * @brief Bitmap allocation and lifetime of sparse file descriptor ranges.
 */

#include "process/descriptor-table.h"

#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_local_sockets
#include "process/foreground/socket.h"
#endif
#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_mqueue
#include "process/message-queue.h"
#endif
#include "kernel/frame-allocator.h"
#if defined(MINIOS_HAS_POSIX)
#include "process/epoll.h"
#include "process/kqueue.h"
#include "process/io-ring.h"
#endif
#include "kernel/placement.h"
#include "kernel/statistics.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Returns the shared description, or null for an empty slot.
 */
OpenDescription* Descriptor::Get() const noexcept {
    return description_;
}

/**
 * @brief Returns the flags of this descriptor only.
 */
unsigned Descriptor::Flags() const noexcept {
    return flags_;
}

/**
 * @brief Sets slot-specific flags without changing the shared resource.
 * @param flags Supported descriptor flags.
 */
void Descriptor::SetFlags(unsigned flags) noexcept {
    flags_ = flags;
}

/**
 * @brief Installs an acquired reference in this empty slot.
 * @param description Open description to retain.
 * @param flags Per-descriptor flags.
 */
void Descriptor::Attach(OpenDescription& description, unsigned flags) noexcept {
    ++description.references_;
    description_ = &description;
    flags_       = flags;
}

/**
 * @brief Releases the stored reference when present.
 * @return True when the description lost its final reference.
 */
bool Descriptor::Reset() noexcept {
    if (description_ == nullptr) {
        return false;
    }
    OpenDescription& description = *description_;
    description_                 = nullptr;
    flags_                       = 0;
    const bool last              = --description.references_ == 0;
#if defined(MINIOS_HAS_POSIX)
    if (last) {
#if MINIOS_MODULE_kqueue
        ForgetKqueueSource(description);
#endif
#if MINIOS_MODULE_io_uring
        ForgetRingSource(description);
#endif
    }
    if (last && description.observers_) {
#if MINIOS_MODULE_epoll
        ForgetEpoll(description);
#endif
    }
#endif
    if (last && description.release_ != nullptr) {
        description.release_(description);
    }
    return last;
}

namespace {

constinit KernelObjectPool<DescriptorDirectory> g_directories;
constinit KernelObjectPool<DescriptorRegion>    g_regions;
}

/**
 * @brief Skips absent regions, using a word scan only inside allocated ranges.
 */
unsigned DescriptorTable::Find(unsigned first, bool occupied) const noexcept {
    if (!occupied && first < next_) {
        first = next_;
    }
    while (first < kDescriptorCount) {
        const bool     low  = first < kDefaultDescriptors;
        const unsigned base = low ? 0 : first & ~(DescriptorRegion::kSpan - 1);
        const unsigned span = low ? kDefaultDescriptors : DescriptorRegion::kSpan;
        const auto*    region =
            !low && directory_ ? directory_->regions_[first / DescriptorRegion::kSpan] : nullptr;
        if (!low && !region) {
            if (!occupied) {
                return first;
            }
            if (!directory_) {
                break;
            }
            first = base + span;
            continue;
        }

        const uint64_t* words = low ? occupied_ : region->occupied_;
        uint64_t        mask  = UINT64_MAX << (first % kBits);
        for (unsigned word = (first - base) / kBits; word < span / kBits; ++word) {
            const uint64_t bits = mask & (occupied ? words[word] : ~words[word]);
            if (bits) {
                return base + word * kBits + __builtin_ctzll(bits);
            }
            mask = UINT64_MAX;
        }
        first = base + span;
    }
    return kDescriptorCount;
}

/**
 * @brief Releases only empty directory branches, including partial allocations.
 */
void DescriptorTable::Prune(unsigned fd) noexcept {
    if (!directory_ || fd < kDefaultDescriptors) {
        return;
    }

    auto*& region = directory_->regions_[fd / DescriptorRegion::kSpan];
    if (region && !region->used_) {
        g_regions.Destroy(*region);
        region = nullptr;
        --directory_->used_;
    }
    if (!directory_->used_) {
        g_directories.Destroy(*directory_);
        directory_ = nullptr;
    }
}

/**
 * @brief Allocates every required index and page before attaching the open description.
 */
bool DescriptorTable::Install(unsigned fd, OpenDescription& file, unsigned flags) noexcept {
    static_assert(kSlots * sizeof(Descriptor) == kPageSize);
    if (fd >= kDescriptorCount || Contains(fd)) {
        return false;
    }

    auto*             pages  = pages_;
    auto*             words  = occupied_;
    DescriptorRegion* region = nullptr;
    const unsigned    slot   = fd % DescriptorRegion::kSpan;
    if (fd >= kDefaultDescriptors) {
        if (!directory_) {
            directory_ = g_directories.Create();
            if (!directory_) {
                ++g_descriptorUsage.failures_;
                return false;
            }
        }
        auto*& entry = directory_->regions_[fd / DescriptorRegion::kSpan];
        if (!entry) {
            entry = g_regions.Create();
            if (!entry) {
                Prune(fd);
                ++g_descriptorUsage.failures_;
                return false;
            }
            ++directory_->used_;
        }
        region = entry;
        pages  = region->pages_;
        words  = region->occupied_;
    }
    if (fd >= kInline && !pages[slot / kSlots]) {
        const uintptr_t frame = ClaimKernelFrame();
        if (!frame) {
            Prune(fd);
            ++g_descriptorUsage.failures_;
            return false;
        }
        pages[slot / kSlots] = new (reinterpret_cast<void*>(frame)) Descriptor[kSlots]{};
    }
    (*this)[fd].Attach(file, flags);
    if (region) {
        ++region->used_;
    }
    g_descriptorUsage.Add();
    words[slot / kBits] |= uint64_t{1} << (fd % kBits);
    if (fd == next_) {
        next_ = Find(fd + 1, false);
    }
    return true;
}

/**
 * @brief Reclaims unused leaf pages while retaining occupied aliases above a lowered limit.
 */
bool DescriptorTable::Reset(unsigned fd, OpenDescription* replacement) noexcept {
    Descriptor& slot = (*this)[fd];
#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_mqueue
    if (auto* file = slot.Get(); file && file->kind_ == DescriptorKind::MESSAGE_QUEUE) {
        CloseMessageDescriptor(*this, fd, *file);
    }
#endif
#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_local_sockets
    if (auto* file = slot.Get(); file && file->kind_ == DescriptorKind::LOCAL_SOCKET) {
        WakeSocketWaiters();
    }
#endif
    const bool last = slot.Reset();
    if (replacement) {
        slot.Attach(*replacement, 0);
        return last;
    }
    --g_descriptorUsage.live_;
    if (fd < next_) {
        next_ = fd;
    }
    auto* pages = pages_;
    auto* words = occupied_;
    if (fd >= kDefaultDescriptors) {
        auto& region = *directory_->regions_[fd / DescriptorRegion::kSpan];
        --region.used_;
        pages = region.pages_;
        words = region.occupied_;
    }
    const unsigned local = fd % DescriptorRegion::kSpan;
    words[local / kBits] &= ~(uint64_t{1} << (fd % kBits));
    if (fd >= kInline) {
        const unsigned page  = local / kSlots;
        const unsigned first = page * (kSlots / kBits);
        uint64_t       live  = words[first];
        if (fd < kSlots) {
            live &= UINT64_MAX << kInline;
        }
        for (unsigned i = 1; i < kSlots / kBits; ++i) {
            live |= words[first + i];
        }
        if (!live) {
            ReleaseKernelFrame(reinterpret_cast<uintptr_t>(pages[page]));
            pages[page] = nullptr;
            Prune(fd);
        }
    }
    return last;
}

}  // namespace XOS::MiniOS::Detail

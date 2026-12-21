/**
 * @file physical-pages.cc
 * @brief Boot reservations and on-demand page allocation on Arm virt.
 */

#include "arch/arm64/physical-pages.h"

#include "arch/arm64/boot-system.h"
#include "arch/arm64/mmu.h"
#include "arch/arm64/high-memory.h"
#include "kernel/console.h"
#include "arch/arm64/smp.h"
#include "arch/arm64/virt-topology.h"
#include "kernel/placement.h"

extern "C" char __image_end[];

namespace XOS::MiniOS::Detail {

namespace {

/*
 * The linker keeps the kernel and its boot stack in one writable image aperture.
 * Reuse whole trailing pages up to the first firmware reservation or system volume.
 * The reference table covers at most one aperture, independent of installed RAM.
 */
constexpr size_t    kReserveLimit  = kUserAperture / kUserPage;
constinit uintptr_t g_reserveStart = 0;
constinit size_t    g_reservePages = 0;
constinit size_t    g_reserveUsed  = 0;
constinit uint32_t  g_reserveReferences[kReserveLimit]{};

/**
 * @brief Locates a page in the verified tail of the kernel mapping.
 * @param index Page number below the boot-time reserve size.
 * @return Aligned physical address with a writable supervisor mapping.
 */
uintptr_t ReserveFrame(size_t index) noexcept {
    return g_reserveStart + index * kUserPage;
}

/*
 * Store links only in free frames. The incoming link permits direct removal
 * of any page selected by the contiguous allocation bitmap.
 */
struct FreeFrame {
    /**
     * @brief Next frame on this free list.
     */
    FreeFrame* next_;

    /**
     * @brief Pointer slot referencing this frame for constant-time removal.
     */
    FreeFrame** link_;
};

/*
 * Only the slow path shares the intrusive free list and the boot RAM cursor.
 */
constinit unsigned   g_poolLock      = 0;
constinit FreeFrame* g_free          = nullptr;
constinit uintptr_t  g_next          = 0;
constinit uintptr_t  g_end           = 0;
constinit uintptr_t  g_ramBase       = 0;
constinit uint32_t*  g_ramReferences = nullptr;

/*
 * Only consulted when a contiguous allocation cannot use fresh RAM. Never inspect
 * the reference counters of live pages, which other CPUs can be updating.
 */
constinit uint64_t  g_reserveFree[(kReserveLimit + 63) / 64]{};
constinit uint64_t* g_ramFree = nullptr;

/*
 * Store each block's real length, including partial banks. Metadata for
 * individual pages lives in that block and is initialized only on demand.
 */
constexpr size_t     kBanks = HighMemory::kLimit / HighMemory::kBlock;
constinit uint32_t   g_bankPages[kBanks]{};
constinit size_t     g_bankCount    = 0;
constinit uintptr_t  g_highNext     = 0;
constinit uintptr_t  g_highFloor    = 0;
constinit FreeFrame* g_highFree     = nullptr;
constinit size_t     g_highCapacity = 0;
constinit size_t     g_highLive     = 0;
constinit uintptr_t  g_highest      = 0;

/**
 * @brief Takes the shared pool lock. Allocator paths never sleep or issue remote callbacks.
 */
void LockPool() noexcept {
    while (__atomic_exchange_n(&g_poolLock, 1u, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&g_poolLock, __ATOMIC_RELAXED)) {
            asm volatile("yield");
        }
    }
}

/**
 * @brief Publishes all changes to the shared pool.
 */
void UnlockPool() noexcept {
    __atomic_store_n(&g_poolLock, 0u, __ATOMIC_RELEASE);
}

/**
 * @brief Acquires a released page, including its reference counter and previous contents.
 * @param cpu Owner of the slot, possibly a remote CPU during exhaustion.
 * @return Physical frame or zero if the slot is empty.
 */
uintptr_t TakeCachedFrame(unsigned cpu) noexcept {
    auto& slot = CpuFrameSlot(cpu);
    return __atomic_load_n(&slot, __ATOMIC_RELAXED)
               ? __atomic_exchange_n(&slot, uintptr_t{0}, __ATOMIC_ACQUIRE)
               : 0;
}

/**
 * @brief Finds the reference counter for an allocated page.
 * @details CPU 0 owns shared references. Workers only release exclusively writable
 * private frames. A cache exchange or the pool lock transfers exclusive ownership.
 * @param page Physical page in the built-in reserve or discovered RAM interval.
 * @return Counter stored independently of the page contents.
 */
uint32_t& References(uintptr_t page) noexcept {
    const auto reserve = g_reserveStart;
    if (page >= reserve && page - reserve < g_reservePages * kUserPage) {
        return g_reserveReferences[(page - reserve) / kUserPage];
    }

    if (page >= HighMemory::kFirst) {
        const auto base = page & ~(HighMemory::kBlock - 1);
        return reinterpret_cast<uint32_t*>(base)[(page - base) / kUserPage];
    }
    return g_ramReferences[(page - g_ramBase) / kUserPage];
}

/**
 * @brief Marks pages on the shared free list under the pool lock.
 */
void MarkFree(uintptr_t page, bool free) noexcept {
    const uintptr_t reserve = g_reserveStart;
    const bool      small   = page >= reserve && page - reserve < g_reservePages * kUserPage;
    const size_t    index   = (page - (small ? reserve : g_ramBase)) / kUserPage;
    auto&           word    = (small ? g_reserveFree : g_ramFree)[index / 64];
    const uint64_t  bit     = uint64_t{1} << (index % 64);
    word                    = free ? word | bit : word & ~bit;
}

/**
 * @brief Locates a complete span before removing a single frame.
 */
uintptr_t FindSpan(uintptr_t base, const uint64_t* free, size_t pages, size_t count) noexcept {
    size_t length = 0;
    for (size_t i = 0; i < pages; ++i) {
        if (!(i % 64) && !free[i / 64]) {
            length = 0;
            i += 63;
        } else if (free[i / 64] & (uint64_t{1} << (i % 64))) {
            if (++length == count) {
                return base + (i + 1 - count) * kUserPage;
            }
        } else {
            length = 0;
        }
    }
    return 0;
}

/**
 * @brief Keep small systems' single frames and task records at opposite ends.
 * @details On small systems at most eight bitmap words cover the entire reserve.
 * The free list can otherwise scatter private pages over every six-page span.
 * Called under the pool lock with at least one free frame.
 */
uintptr_t LowestReserveFrame() noexcept {
    for (size_t word = 0; word < (g_reservePages + 63) / 64; ++word) {
        if (const uint64_t bits = g_reserveFree[word]) {
            const size_t index = word * 64 + __builtin_ctzll(bits);
            return ReserveFrame(index);
        }
    }
    return reinterpret_cast<uintptr_t>(g_free);
}

/**
 * @brief Returns one exclusive page to the shared pool.
 */
void PushFree(uintptr_t page) noexcept {
    auto* frame = new (reinterpret_cast<void*>(page)) FreeFrame{g_free, &g_free};
    if (g_free) {
        g_free->link_ = &frame->next_;
    }
    g_free = frame;
    MarkFree(page, true);
}

/**
 * @brief Unlinks a known free frame under the pool lock.
 */
void RemoveFree(uintptr_t page) noexcept {
    auto* frame   = reinterpret_cast<FreeFrame*>(page);
    *frame->link_ = frame->next_;
    if (frame->next_) {
        frame->next_->link_ = frame->link_;
    }
    MarkFree(page, false);
}

}  // namespace

/**
 * @brief Finds the page-aligned interval outside the kernel, devices, CPU stacks and firmware data.
 */
void InitializePhysicalPages() noexcept {
    const auto top   = reinterpret_cast<uintptr_t>(__image_end);
    g_reserveStart   = (top + kUserPage - 1) & ~(kUserPage - 1);
    const auto limit = kBootSystemBase < VirtRamEnd() ? kBootSystemBase : VirtRamEnd();
    const auto end   = VirtAllocationEnd(g_reserveStart, limit);
    if (end > g_reserveStart && end - g_reserveStart <= kUserAperture) {
        g_reservePages = (end - g_reserveStart) / kUserPage;
    }

    g_next = (CpuStorageEnd() + kUserPage - 1) & ~(kUserPage - 1);
    g_end  = VirtAllocationEnd(
                 g_next, VirtRamEnd() < HighMemory::kFirst ? VirtRamEnd() : HighMemory::kFirst) &
             ~(kUserPage - 1);

    /*
     * Reserve a dense counter array before handing out scheduler memory or frames.
     */
    const size_t ramPages = AvailableBootRam() / kUserPage;
    g_ramBase             = g_next;
    const size_t words    = (ramPages + 63) / 64;
    g_ramReferences       = static_cast<uint32_t*>(ReserveBootRam(
        ((ramPages + 1) & ~size_t{1}) * sizeof(uint32_t) + words * sizeof(uint64_t)));
    if (g_ramReferences) {
        g_ramFree = reinterpret_cast<uint64_t*>(g_ramReferences + ((ramPages + 1) & ~size_t{1}));
        __builtin_memset(g_ramFree, 0, words * sizeof(uint64_t));
    }
}

/**
 * @brief Reports contiguous memory that has yet to be claimed.
 * @return Bytes available after the fixed reservations.
 */
size_t AvailableBootRam() noexcept {
    return g_end > g_next ? g_end - g_next : 0;
}

/**
 * @brief Takes a contiguous prefix of the unallocated physical interval.
 * @param bytes Positive size in bytes rounded up to a page boundary.
 * @return Address of the region or null if it does not fit.
 */
void* ReserveBootRam(size_t bytes) noexcept {
    if (bytes == 0 || bytes > AvailableBootRam()) {
        return nullptr;
    }

    const uintptr_t first = g_next;
    g_next += (bytes + kUserPage - 1) & ~(kUserPage - 1);
    return reinterpret_cast<void*>(first);
}

/**
 * @brief Adds one eligible direct block without clearing a RAM-sized reference array.
 * @param base Start of an installed privileged block.
 * @param limit Exclusive RAM bound after firmware and CPU limits.
 */
void AddMappedBank(uintptr_t base, uintptr_t limit) noexcept {
    const size_t bank = base / HighMemory::kBlock;
    const auto   end  = base + HighMemory::kBlock;
    g_bankPages[bank] = static_cast<uint32_t>(((end < limit ? end : limit) - base) / kUserPage);
    if (bank >= g_bankCount) {
        g_bankCount = bank + 1;
    }
    g_highCapacity += HighMemory::Payload(base, limit);
}

/**
 * @brief Takes one frame from a recycled list or a lazily opened GiB block.
 * @return Direct address or zero if no frame is available.
 */
uintptr_t ClaimMappedPage() noexcept {
    if (!g_highCapacity) {
        return ClaimPhysicalPage();
    }
    LockPool();
    uintptr_t page = 0;
    if (g_highFree) {
        page       = reinterpret_cast<uintptr_t>(g_highFree);
        g_highFree = g_highFree->next_;
    } else {
        if (g_highNext == g_highFloor) {
            while (g_bankCount) {
                const auto bank = --g_bankCount;
                if (g_bankPages[bank]) {
                    const auto base = bank * HighMemory::kBlock;
                    g_highNext      = base + g_bankPages[bank] * kUserPage;
                    g_highFloor = g_highNext - HighMemory::Payload(base, g_highNext) * kUserPage;
                    break;
                }
            }
        }
        if (g_highNext > g_highFloor) {
            g_highNext -= kUserPage;
            page = g_highNext;
        }
    }
    if (page) {
        ++g_highLive;
        if (page > g_highest) {
            g_highest = page;
        }
        References(page) = 1;
    }
    UnlockPool();
    return page ? page : ClaimPhysicalPage();
}

/**
 * @brief Prints independent discovery, mapping and allocation measurements.
 */
void ReportPhysicalMemory() noexcept {
    LockPool();
    const auto live    = g_highLive;
    const auto highest = g_highest;
    UnlockPool();
    WriteText("ram MiB ");
    WriteNumber((VirtRamEnd() - HighMemory::kBlock) >> 20);
    WriteText(" high pages ");
    WriteNumber(g_highCapacity);
    WriteText(" live ");
    WriteNumber(live);
    WriteText(" highest MiB ");
    WriteNumber(highest >> 20);
    WriteCharacter('\n');
}

/**
 * @brief Reuses an old frame before claiming previously unused RAM.
 * @return Frame address or zero if no memory remains.
 */
uintptr_t ClaimPhysicalPage() noexcept {
    const unsigned count = CpuCount();
    const unsigned cpu   = CpuIndex();
    if (count > 1) {
        if (const uintptr_t local = TakeCachedFrame(cpu)) {
            References(local) = 1;
            return local;
        }
        LockPool();
    }
    uintptr_t page = reinterpret_cast<uintptr_t>(g_free);
    if (page != 0) {
        if (!g_ramFree) {
            page = LowestReserveFrame();
        }
        RemoveFree(page);
    } else if (g_reserveUsed < g_reservePages) {
        page = ReserveFrame(g_reserveUsed++);
    } else {
        page = reinterpret_cast<uintptr_t>(ReserveBootRam(kUserPage));
    }
    if (count > 1) {
        UnlockPool();

        /*
         * Cold path only. Never strand one page per idle core when RAM runs out.
         */
        for (unsigned other = 0; !page && other < count; ++other) {
            page = TakeCachedFrame(other);
        }
    }
    if (page != 0) {
        References(page) = 1;
    }
    return page;
}

/**
 * @brief Takes a contiguous extent for a task with embedded page tables.
 * @details Normal allocations advance one cursor. Under pressure merge unused
 * tails and per-CPU caches into the shared pool before searching for a span.
 */
uintptr_t ClaimPhysicalRun(size_t count) noexcept {
    if (count == 1) {
        return ClaimPhysicalPage();
    }
    if (!count || count > SIZE_MAX / kUserPage) {
        return 0;
    }

    const unsigned cpus = CpuCount();
    if (cpus > 1) {
        LockPool();
    }
    uintptr_t base = reinterpret_cast<uintptr_t>(ReserveBootRam(count * kUserPage));
    if (!base && g_ramFree && count <= g_reservePages - g_reserveUsed) {
        base = ReserveFrame(g_reserveUsed);
        g_reserveUsed += count;
    }
    if (!base) {
        while (g_reserveUsed < g_reservePages) {
            PushFree(ReserveFrame(g_reserveUsed++));
        }
        while (AvailableBootRam()) {
            PushFree(reinterpret_cast<uintptr_t>(ReserveBootRam(kUserPage)));
        }
        if (cpus > 1) {
            for (unsigned cpu = 0; cpu < cpus; ++cpu) {
                if (uintptr_t page = TakeCachedFrame(cpu)) {
                    PushFree(page);
                }
            }
        }

        /*
         * Prefer high reserve addresses, keeping low frames together for single-page churn.
         */
        size_t span = 0;
        for (size_t i = g_reservePages; i-- > 0;) {
            span = (g_reserveFree[i / 64] >> (i % 64)) & 1 ? span + 1 : 0;
            if (span == count) {
                base = ReserveFrame(i);
                break;
            }
        }
        if (!base && g_ramFree) {
            base = FindSpan(g_ramBase, g_ramFree, (g_end - g_ramBase) / kUserPage, count);
        }
        if (base) {
            for (size_t i = 0; i < count; ++i) {
                RemoveFree(base + i * kUserPage);
            }
        }
    }
    if (cpus > 1) {
        UnlockPool();
    }
    if (base) {
        for (size_t i = 0; i < count; ++i) {
            References(base + i * kUserPage) = 1;
        }
    }
    return base;
}

/**
 * @brief Returns a dedicated task extent in one transaction, without splitting it across caches.
 */
void ReleasePhysicalRun(uintptr_t base, size_t count) noexcept {
    if (count == 1) {
        ReleasePhysicalPage(base);
        return;
    }

    const bool parallel = CpuCount() > 1;
    for (size_t i = 0; i < count; ++i) {
        References(base + i * kUserPage) = 0;
    }
    if (parallel) {
        LockPool();
    }

    /*
     * Preserve a contiguous tail for the next grow, including on fragmented systems.
     */
    const uintptr_t reserve = g_reserveStart;
    const uintptr_t end     = base + count * kUserPage;
    if (base >= g_ramBase && end == g_next) {
        g_next = base;
    } else if (g_ramFree && base >= reserve && end == reserve + g_reserveUsed * kUserPage) {
        g_reserveUsed -= count;
    } else {
        for (size_t i = count; i; --i) {
            PushFree(base + (i - 1) * kUserPage);
        }
    }
    if (parallel) {
        UnlockPool();
    }
}

/**
 * @brief Retains a frame while installing another mapping to it.
 * @param page Allocated physical frame address.
 */
void RetainPhysicalPage(uintptr_t page) noexcept {
    ++References(page);
}

/**
 * @brief Tests whether a frame must be copied before writing to it privately.
 * @param page Allocated physical frame address.
 * @return True when another owner still refers to the frame.
 */
bool IsPhysicalPageShared(uintptr_t page) noexcept {
    return References(page) > 1;
}

/**
 * @brief Removes a reference and returns an unowned frame to the free list.
 * @param page Address of a frame no longer needed by the releasing owner.
 */
void ReleasePhysicalPage(uintptr_t page) noexcept {
    const unsigned remaining = --References(page);
    if (remaining == 1 && g_exclusiveFrameHook) {
        g_exclusiveFrameHook(page);
    } else if (!remaining) {
        if (page >= HighMemory::kFirst) {
            LockPool();
            g_highFree = new (reinterpret_cast<void*>(page)) FreeFrame{g_highFree, nullptr};
            --g_highLive;
            UnlockPool();
            return;
        }
        const bool parallel = CpuCount() > 1;
        if (parallel) {
            auto& slot = CpuFrameSlot(CpuIndex());

            /*
             * Only the owning CPU fills this slot. Remote reclaim can only empty it.
             */
            if (!__atomic_load_n(&slot, __ATOMIC_RELAXED)) {
                __atomic_store_n(&slot, page, __ATOMIC_RELEASE);
                return;
            }
            LockPool();
        }
        PushFree(page);
        if (parallel) {
            UnlockPool();
        }
    }
}

}  // namespace XOS::MiniOS::Detail

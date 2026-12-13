/**
 * @file packet-queue.h
 * @brief One independently serviced split ring per Ethernet queue and direction.
 */

#ifndef MINIOS_DRIVERS_PACKET_QUEUE_H
#define MINIOS_DRIVERS_PACKET_QUEUE_H

#include "drivers/virtio-net.h"

#include "arch/arm64/mmu.h"
#include "drivers/dma.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail::Ethernet {

/**
 * @brief Eight independent frames per direction including modern transport headers.
 */
constexpr size_t kSlots      = 8;
constexpr size_t kHeader     = 12;
constexpr size_t kFrameLimit = 1514;
constexpr size_t kBufferSize = 2048;
static_assert(kBufferSize == kTxStorage);

/**
 * @brief Device-visible split-queue descriptor.
 */
struct Descriptor {
    /**
     * @brief Guest physical memory address.
     */
    uint64_t address_;

    /**
     * @brief Number of bytes advertised.
     */
    uint32_t count_;

    /**
     * @brief Device write flag for RX.
     */
    uint16_t flags_;

    /**
     * @brief Unused chaining field.
     */
    uint16_t next_;
};

/**
 * @brief One DMA ring and its independent packet buffers.
 */
class PacketQueue {
public:

    /**
     * @brief Registers this queue's addresses and prepares its descriptors.
     * @param base VirtIO MMIO base address.
     * @param number Even for receive, odd for transmit.
     * @return True when the device supports the requested queue size.
     */
    bool Initialize(uintptr_t base, unsigned number) noexcept {
        Mmio32(base + 0x30) = number;
        if (Mmio32(base + 0x34) < kSlots) {
            return false;
        }

        /*
         * Split pages keep the device usable under physical memory fragmentation.
         * The managed release action owns a partially allocated ring as well.
         */
        for (auto& page : pages_) {
            page = ClaimDmaFrame();
            if (!page) {
                return false;
            }
        }
        base_   = base;
        number_ = number;
        for (unsigned index = 0; index < kSlots; ++index) {
            descriptors_[index] = {
                reinterpret_cast<uintptr_t>(Buffer(index)),
                kBufferSize,
                static_cast<uint16_t>((number & 1) == 0 ? 2 : 0),
                0};
            if ((number & 1) == 0) {
                Ring(index);
            }
        }
        Mmio32(base + 0x38) = kSlots;
        SetAddress(0x80, descriptors_);
        SetAddress(0x90, available_);
        SetAddress(0xa0, used_);
        Barrier();
        Mmio32(base + 0x44) = 1;
        return true;
    }

    /**
     * @brief Returns every acquired page, including partial allocations, after DMA stops.
     */
    void Release() noexcept {
        for (auto& page : pages_) {
            if (page) {
                ReleaseDmaFrame(page);
                page = 0;
            }
        }
        for (auto& busy : in_flight_) {
            busy = false;
        }
        consumed_     = 0;
        available_[1] = 0;
        used_[0]      = 0;
    }

    /**
     * @brief Notifies the device of fully published descriptors.
     */
    void Notify() const noexcept {
        Barrier();
        Mmio32(base_ + 0x50) = number_;
    }

    /**
     * @brief Recycles RX buffers after dispatching complete frames.
     * @param receive Callback consuming a kernel-owned frame copy.
     */
    unsigned Receive(void (*receive)(const uint8_t*, size_t) noexcept, unsigned budget) noexcept {
        const uint16_t published = Published();
        unsigned       recycled  = 0;
        unsigned       remaining = budget ? budget : kSlots;
        while (consumed_ != published && remaining--) {
            const unsigned slot   = consumed_++ % kSlots;
            const uint32_t index  = used_[1 + slot * 2];
            const uint32_t length = used_[2 + slot * 2];
            if (index >= kSlots) {
                continue;
            }
            if (length >= kHeader && length <= kHeader + kFrameLimit) {
                uint8_t frame[kFrameLimit];
                for (size_t byte = kHeader; byte < length; ++byte) {
                    frame[byte - kHeader] = Buffer(index)[byte];
                }
                receive(frame, length - kHeader);
            }
            Ring(index);
            ++recycled;
        }
        if (recycled) {
            Notify();
        }
        return recycled;
    }

    /**
     * @brief Claims one unused coherent slot for a CPU or DMA producer.
     * @return Slot index, or kSlots on backpressure.
     */
    unsigned Reserve() noexcept {
        const uint16_t published = Published();
        while (consumed_ != published) {
            const uint32_t index = used_[1 + (consumed_++ % kSlots) * 2];
            if (index < kSlots) {
                in_flight_[index] = false;
            }
        }

        for (unsigned index = 0; index < kSlots; ++index) {
            if (in_flight_[index]) {
                continue;
            }
            in_flight_[index] = true;
            return index;
        }

        return kSlots;
    }

    /**
     * @brief Returns exclusive storage before publishing a TX descriptor.
     * @param index Previously reserved slot.
     * @return Kernel alias to the entire coherent slot.
     */
    uint8_t* Storage(unsigned index) noexcept {
        return const_cast<uint8_t*>(Buffer(index));
    }

    /**
     * @brief Commits an Ethernet slice, or rolls back an unused reservation.
     * @param index Reserved slot.
     * @param start Byte offset of the Ethernet header.
     * @param length Frame bytes excluding the transport header, zero to abort.
     * @return True if the frame was published.
     */
    bool Commit(unsigned index, size_t start, size_t length) noexcept {
        if (index >= kSlots || !in_flight_[index]) {
            return false;
        }

        const size_t padded = length < 60 ? 60 : length;
        if (!length || start < kHeader || length > kFrameLimit || start > kBufferSize - padded) {
            in_flight_[index] = false;
            return false;
        }

        auto* frame = Storage(index) + start;
        __builtin_memset(frame - kHeader, 0, kHeader);
        __builtin_memset(frame + length, 0, padded - length);
        descriptors_[index].address_ = reinterpret_cast<uintptr_t>(frame - kHeader);
        descriptors_[index].count_   = kHeader + padded;
        Ring(index);
        Notify();
        return true;
    }

private:

    /**
     * @brief Orders DMA memory reads and writes against ring indices and MMIO.
     */
    static void Barrier() noexcept {
#if defined(__aarch64__)
        asm volatile("dmb sy" ::: "memory");
#else
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
    }

    /**
     * @brief Publishes a queue structure's physical address.
     * @param offset Low-address MMIO register offset.
     * @param pointer Identity-mapped DMA structure.
     */
    void SetAddress(uintptr_t offset, const volatile void* pointer) const noexcept {
        const uintptr_t address    = reinterpret_cast<uintptr_t>(pointer);
        Mmio32(base_ + offset)     = static_cast<uint32_t>(address);
        Mmio32(base_ + offset + 4) = static_cast<uint32_t>(address >> 32);
    }

    /**
     * @brief Makes one descriptor available to the device.
     * @param index Descriptor ID.
     */
    void Ring(unsigned index) noexcept {
        const uint16_t next           = available_[1];
        available_[2 + next % kSlots] = static_cast<uint16_t>(index);
        Barrier();
        available_[1] = next + 1;
    }

    /**
     * @brief Snapshots the used index before reading device-written completions.
     * @return Total completed descriptor count, modulo 65536.
     */
    uint16_t Published() const noexcept {
        const auto index = static_cast<uint16_t>(used_[0] >> 16);
        Barrier();
        return index;
    }

    /**
     * @brief Queue transport base.
     */
    uintptr_t base_;

    /**
     * @brief Queue index written to the notification register.
     */
    unsigned number_;

    /**
     * @brief Last consumed device completion.
     */
    uint16_t consumed_;

    /**
     * @brief TX buffers still owned by the device.
     */
    bool in_flight_[kSlots];

    /**
     * @brief Driver descriptor table.
     */
    alignas(16) Descriptor descriptors_[kSlots];

    /**
     * @brief Driver-published ring.
     */
    alignas(2) volatile uint16_t available_[2 + kSlots];

    /**
     * @brief Device-published ring.
     */
    alignas(4) volatile uint32_t used_[1 + 2 * kSlots];

    /**
     * @brief Pairs of DMA buffers allocated only while a NIC is attached.
     */
    uintptr_t pages_[kSlots / 2];

    /**
     * @brief Locates one frame without requiring physically contiguous pages.
     * @param index Descriptor ID below kSlots.
     * @return DMA buffer that never straddles a page.
     */
    volatile uint8_t* Buffer(unsigned index) const noexcept {
        static_assert(kBufferSize * 2 <= kUserPage && kSlots % 2 == 0);
        return reinterpret_cast<volatile uint8_t*>(pages_[index / 2] + (index % 2) * kBufferSize);
    }
};

}  // namespace XOS::MiniOS::Detail::Ethernet

#endif

/**
 * @file ramfb.cc
 * @brief Publishes an XRGB8888 scanout to the emulated fw_cfg DMA interface.
 */

#include "drivers/ramfb.h"

#include "drivers/mmio.h"
#include "arch/arm64/boot-system.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Arm virt fw_cfg MMIO port and file selectors.
 */
constexpr uintptr_t kFwBase            = 0x09020000;
constexpr uint16_t  kFileDirectory     = 0x19;
constexpr uint32_t  kDmaSelectAndWrite = 0x18;
constexpr uint32_t  kXrgb8888          = 0x34325258;
constexpr char      kRamfbFile[]       = "etc/ramfb";

/*
 * Page-aligned guest RAM used directly by QEMU as the display surface.
 */
constexpr uintptr_t kFrameAddress = kBootSystemBase + kBootSystemCapacity;
static_assert(kDisplayWidth * kDisplayHeight * sizeof(uint32_t) <= 2 * 1024 * 1024);

/**
 * @brief Selects one fw_cfg record for successive byte reads.
 * @param selector fw_cfg record identifier.
 */
void Select(uint16_t selector) noexcept {
    *reinterpret_cast<volatile uint16_t*>(kFwBase + 8) = __builtin_bswap16(selector);
}

/**
 * @brief Reads the next byte of the selected record.
 * @return Next byte on the fw_cfg data stream.
 */
uint8_t ReadByte() noexcept {
    return *reinterpret_cast<volatile uint8_t*>(kFwBase);
}

/**
 * @brief Reads a field encoded in network order.
 * @param bytes Number of bytes to read, between one and four.
 * @return Decoded field value.
 */
uint32_t ReadWord(unsigned bytes) noexcept {
    uint32_t value = 0;
    for (unsigned index = 0; index < bytes; ++index) {
        value = (value << 8) | ReadByte();
    }
    return value;
}

/**
 * @brief Finds the writable ramfb configuration record.
 * @return File selector, or zero when the device does not expose ramfb.
 */
uint16_t FindRamfb() noexcept {
    Select(0);
    if (ReadWord(4) != 0x51454d55) {
        return 0;
    }

    Select(1);
    if ((ReadByte() & 2u) == 0) {
        return 0;
    }

    Select(kFileDirectory);
    const uint32_t count = ReadWord(4);
    if (count > 4096) {
        return 0;
    }

    /*
     * Each directory entry contains size, selector, reserved bytes and a 56-byte file name.
     */
    for (uint32_t entry = 0; entry < count; ++entry) {
        const uint32_t size     = ReadWord(4);
        const auto     selector = static_cast<uint16_t>(ReadWord(2));
        static_cast<void>(ReadWord(2));
        bool matches = size == 28;
        for (unsigned index = 0; index < 56; ++index) {
            const uint8_t byte = ReadByte();
            if (index < sizeof(kRamfbFile) && byte != kRamfbFile[index]) {
                matches = false;
            }
        }
        if (matches) {
            return selector;
        }
    }
    return 0;
}

}  // namespace

/**
 * @brief Configures the emulated scanout with the physical address of its pixel buffer.
 * @return Framebuffer address, or null on headless boot or firmware error.
 */
uint32_t* InitializeRamFramebuffer() noexcept {
    const uint16_t selector = FindRamfb();
    if (selector == 0) {
        return nullptr;
    }

    /*
     * Encode the packed ramfb record as seven big-endian words. RAM is identity mapped.
     */
    const uint64_t            pixels   = kFrameAddress;
    alignas(8) const uint32_t config[] = {
        __builtin_bswap32(static_cast<uint32_t>(pixels >> 32)),
        __builtin_bswap32(static_cast<uint32_t>(pixels)),
        __builtin_bswap32(kXrgb8888),
        0,
        __builtin_bswap32(kDisplayWidth),
        __builtin_bswap32(kDisplayHeight),
        __builtin_bswap32(kDisplayWidth * sizeof(uint32_t)),
    };

    /*
     * The DMA header is also big-endian. QEMU finishes the transaction on the low-address write.
     */
    const uint64_t                configAddress = reinterpret_cast<uintptr_t>(config);
    alignas(16) volatile uint32_t dma[]         = {
        __builtin_bswap32((static_cast<uint32_t>(selector) << 16) | kDmaSelectAndWrite),
        __builtin_bswap32(sizeof(config)),
        __builtin_bswap32(static_cast<uint32_t>(configAddress >> 32)),
        __builtin_bswap32(static_cast<uint32_t>(configAddress)),
    };
    const uint64_t dmaAddress = reinterpret_cast<uintptr_t>(dma);
    asm volatile("dmb sy" ::: "memory");
    Mmio32(kFwBase + 16) = __builtin_bswap32(static_cast<uint32_t>(dmaAddress >> 32));
    Mmio32(kFwBase + 20) = __builtin_bswap32(static_cast<uint32_t>(dmaAddress));
    asm volatile("dmb sy" ::: "memory");
    return dma[0] == 0 ? reinterpret_cast<uint32_t*>(kFrameAddress) : nullptr;
}

}  // namespace XOS::MiniOS::Detail

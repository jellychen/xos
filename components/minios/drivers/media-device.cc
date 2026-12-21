/**
 * @file media-device.cc
 * @brief VirtIO block and shared-memory sector transport for removable media.
 */

#include "drivers/media-device.h"

#include "fs/media.h"

#if MINIOS_MODULE_usb_storage && (defined(__i386__) || defined(__x86_64__))
#include "arch/pc-common/usb-storage.h"
#define MINIOS_PC_USB 1
#endif

#if defined(MINIOS_HAS_POSIX)
#include "drivers/virtio-block.h"
#endif

namespace XOS::MiniOS::Detail {

#if defined(MINIOS_HAS_POSIX)

uint32_t MediaCapacity() noexcept {
    const auto size = GetBlockCapacity();
    return size <= UINT32_MAX ? size : 0;
}

bool MediaDeviceIo(uint32_t sector, uint8_t* bytes, bool write) noexcept {
    return TransferBlocks(sector, bytes, 1, write);
}

bool FlushMediaDevice() noexcept {
    return FlushBlockDevice();
}

#else

/*
 * The host supplies capacity at offset four before the first open. A single
 * scheduler owns the mailbox. Byte status avoids guest byte-order assumptions.
 */
extern "C" {
alignas(64) constinit uint8_t MiniOSMediaPort[528]{};
}

namespace {

/**
 * @brief Serializes one transfer and waits for bounded completion by the host.
 * @param command Read, write or synchronize.
 * @param sector Starting sector for read and write.
 * @param bytes Caller-owned sector buffer, null for flush.
 * @return True when the host acknowledges this request.
 */
bool Submit(uint8_t command, uint32_t sector, uint8_t* bytes) noexcept {
    auto* port = MiniOSMediaPort;
    if (__atomic_load_n(port, __ATOMIC_ACQUIRE) != 0) {
        return false;
    }
    for (unsigned i = 0; i < 4; ++i) {
        port[8 + i] = sector >> (8 * i);
    }
    if (command == 2) {
        __builtin_memcpy(port + 16, bytes, 512);
    }
    __atomic_store_n(port, command, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 100000000; ++i) {
        const uint8_t status = __atomic_load_n(port, __ATOMIC_ACQUIRE);
        if (status == 0 || status == 255) {
            if (!status && command == 1) {
                __builtin_memcpy(bytes, port + 16, 512);
            }
            return !status;
        }
    }
    return false;
}

}  // namespace

uint32_t MediaCapacity() noexcept {
    const auto capacity = Media32(MiniOSMediaPort + 4);
#if MINIOS_PC_USB
    return capacity ? capacity : UsbCapacity();
#else
    return capacity;
#endif
}

bool MediaDeviceIo(uint32_t sector, uint8_t* bytes, bool write) noexcept {
#if MINIOS_PC_USB
    if (!Media32(MiniOSMediaPort + 4)) {
        return UsbSector(sector, bytes, write);
    }
#endif
    return sector < MediaCapacity() && Submit(write ? 2 : 1, sector, bytes);
}

bool FlushMediaDevice() noexcept {
#if MINIOS_PC_USB
    if (!Media32(MiniOSMediaPort + 4)) {
        return UsbFlush();
    }
#endif
    return Submit(3, 0, nullptr);
}

#endif

}  // namespace XOS::MiniOS::Detail

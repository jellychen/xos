/**
 * @file session.cc
 * @brief Desktop device ownership and checked framebuffer transfers.
 */

#include "graphics/session.h"

#include "abi/display.h"
#include "abi/poll.h"
#include "drivers/ramfb.h"
#include "drivers/virtio-input.h"
#include "process/pipe.h"
#include "process/pty.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * Hardware ownership belongs to one process at a time. It is never inherited by fork.
 */
constinit uint32_t* g_pixels    = nullptr;
constinit unsigned  g_owner     = 0;
constexpr unsigned  kInputBatch = 32;

/**
 * @brief Acquires the display and returns packed dimensions in the ABI register.
 * @param caller Process requesting exclusive ownership.
 * @return Width in the high word and height in the low word, or a negative ABI error.
 */
int64_t Acquire(unsigned caller) noexcept {
    if (g_owner != 0 && caller != g_owner) {
        return -kBusy;
    }
    if (g_owner == 0) {
        /*
         * Bounded drain keeps input from the previous session out of the new one.
         */
        InputEvent stale[kInputBatch];
        for (unsigned batch = 0; batch < 4; ++batch) {
            static_cast<void>(ReadVirtioInput(stale, kInputBatch));
        }
        g_owner = caller;
    }
    return (static_cast<uint64_t>(kDisplayWidth) << 32) | kDisplayHeight;
}

/**
 * @brief Copies a clipped rectangular update from user memory to the scanout.
 * @param space Caller's address space.
 * @param source Packed XRGB8888 source rows.
 * @param descriptor User pointer to the geometry record.
 * @return Zero or an ABI error.
 */
int Present(const AddressSpace& space, uintptr_t source, uintptr_t descriptor) noexcept {
    DisplayRegion region;
    if (!space.Read(&region, descriptor, sizeof(region))) {
        return -kFault;
    }
    if (region.width_ == 0 || region.height_ == 0 || region.x_ >= kDisplayWidth ||
        region.y_ >= kDisplayHeight || region.width_ > kDisplayWidth - region.x_ ||
        region.height_ > kDisplayHeight - region.y_) {
        return -kInvalid;
    }

    const size_t rowBytes = region.width_ * sizeof(uint32_t);
    if (!space.Allows(source, rowBytes * region.height_, MemoryAccess::READ_ONLY)) {
        return -kFault;
    }

    uint32_t* row = g_pixels + region.y_ * kDisplayWidth + region.x_;
    for (uint32_t index = 0; index < region.height_; ++index) {
        static_cast<void>(space.Read(row, source, rowBytes));
        source += rowBytes;
        row += kDisplayWidth;
    }
    asm volatile("dmb sy" ::: "memory");
    return 0;
}

/**
 * @brief Consumes a batch of keyboard or tablet events, parking an empty read.
 * @param caller Owning display process.
 * @param args Event array, event capacity, output descriptors and descriptor count. A zero
 * descriptor count treats the third argument as the legacy fd plus one, with zero for no fd.
 * @return Events written, zero for ready output, the I/O wait marker or a negative error.
 */
int ReadInput(Process& caller, const uint64_t* args) noexcept {
    AddressSpace&   space      = caller.space_;
    const uintptr_t output     = args[0];
    const uint64_t  capacity   = args[1];
    const uint64_t  watched    = args[2];
    const uint64_t  watchCount = args[3];
    if (capacity == 0 || capacity > kInputBatch || watchCount > kDisplayWakeDescriptors) {
        return -kInvalid;
    }
    if (!space.PrepareWrite(output, capacity * sizeof(InputEvent))) {
        return -kFault;
    }

    int descriptors[kDisplayWakeDescriptors];
    if (watchCount != 0 && !space.Read(descriptors, watched, watchCount * sizeof(int))) {
        return -kFault;
    }

    const unsigned         outputs = watchCount == 0 ? (watched != 0 ? 1 : 0) : watchCount;
    const OpenDescription* descriptions[kDisplayWakeDescriptors];
    for (unsigned index = 0; index < outputs; ++index) {
        const uint64_t fd =
            watchCount == 0 ? watched - 1 : static_cast<uint64_t>(descriptors[index]);
        const Descriptor* slot = ResolveDescriptor(caller, fd);
        if (slot == nullptr || (slot->Get()->kind_ != DescriptorKind::PIPE_READ &&
                                slot->Get()->kind_ != DescriptorKind::PTY_MASTER)) {
            return -kBadDescriptor;
        }
        descriptions[index] = slot->Get();
    }

    InputEvent     events[kInputBatch];
    const unsigned count = ReadVirtioInput(events, capacity);
    if (count != 0) {
        static_cast<void>(space.WriteDirect(output, events, count * sizeof(InputEvent)));
        return static_cast<int>(count);
    }
    for (unsigned index = 0; index < outputs; ++index) {
        const OpenDescription& description = *descriptions[index];
        const uint16_t         events      = description.kind_ == DescriptorKind::PTY_MASTER
                                                 ? PtyEvents(description)
                                                 : PipeEvents(description);
        if ((events & (kPollReadMask | kPollHangup)) != 0) {
            return 0;
        }
    }
    return kWaitForIo;
}

}  // namespace

/**
 * @brief Publishes a framebuffer only when the bus has attached a usable input device.
 */
void InitializeGraphicalSession() noexcept {
    uint32_t* pixels = InitializeRamFramebuffer();
    if (pixels != nullptr && HasVirtioInput()) {
        g_pixels = pixels;
    }
}

/**
 * @brief Reports whether the kernel exposes graphical device operations.
 */
bool HasGraphicalSession() noexcept {
    return g_pixels != nullptr;
}

/**
 * @brief Makes the graphical device available after its owner exits.
 * @param pid Exiting process.
 */
void ReleaseGraphicalSession(unsigned pid) noexcept {
    if (g_owner == pid) {
        g_owner = 0;
    }
}

/**
 * @brief Dispatches display and input operations from the owning user process.
 * @param caller Process making a native graphical operation.
 * @param call Syscall number.
 * @param args Saved parameter registers.
 * @return Signed syscall result.
 */
int64_t DispatchGraphics(Process& caller, Syscall call, const uint64_t* args) noexcept {
    if (!HasGraphicalSession()) {
        return -kNoDevice;
    }
    if (call == Syscall::DISPLAY_ACQUIRE) {
        return Acquire(caller.id_);
    }
    if (caller.id_ != g_owner) {
        return -kPermission;
    }
    if (call == Syscall::DISPLAY_PRESENT) {
        return Present(caller.space_, args[0], args[1]);
    }

    return ReadInput(caller, args);
}

}  // namespace XOS::MiniOS::Detail

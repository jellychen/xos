/**
 * @file signal-frame.cc
 * @brief AArch64 native and compatibility signal frames.
 */

#include "arch/arm64/signal-frame.h"

#include "abi/syscall.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * Offsets in compatibility arm64's rt_sigframe: siginfo, ucontext and its reserved extension chain.
 */
constexpr size_t   kInfoBytes       = kSignalInfoSize;
constexpr size_t   kStackOffset     = 144;
constexpr size_t   kMaskOffset      = 168;
constexpr size_t   kFaultOffset     = 304;
constexpr size_t   kRegistersOffset = 312;
constexpr size_t   kSpOffset        = 560;
constexpr size_t   kPcOffset        = 568;
constexpr size_t   kStatusOffset    = 576;
constexpr size_t   kExtensions      = 592;
constexpr size_t   kFrameBytes      = kExtensions + 4096;
constexpr uint32_t kFpsimdMagic     = 0x46508001;
constexpr uint32_t kFpsimdBytes     = 528;
constexpr size_t   kUsedBytes       = kExtensions + kFpsimdBytes + 8;
static_assert(kUsedBytes <= kFrameBytes);
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);
constexpr uint64_t kUserNzcv        = 0xf0000000;
constexpr unsigned kCompatSigreturn = 139;

/*
 * Only the IRQ-masked scheduler CPU stages signal frames here. The suffix
 * after the extension terminator is never imported, so its initial zeroes
 * remain valid even if a previous user return failed validation.
 */
alignas(16) constinit unsigned char g_frame[kFrameBytes]{};

/**
 * @brief Writes a little-endian ABI field to a known frame offset.
 * @param offset Byte offset into the scratch frame.
 * @param value Field to encode.
 * @param bytes Number of field bytes.
 */
void Put(size_t offset, uint64_t value, unsigned bytes = 8) noexcept {
    __builtin_memcpy(g_frame + offset, &value, bytes);
}

/**
 * @brief Decodes a little-endian word from the staged user frame.
 * @param offset Byte offset into the scratch frame.
 * @param bytes Number of field bytes.
 * @return Decoded value.
 */
uint64_t Get(size_t offset, unsigned bytes = 8) noexcept {
    uint64_t value = 0;
    __builtin_memcpy(&value, g_frame + offset, bytes);
    return value;
}

/**
 * @brief Encodes the common signal metadata in the first bytes of the scratch frame.
 * @param info Signal origin and optional queued value.
 */
void EncodeSignalInfo(const SignalInfo& info) noexcept {
    __builtin_memset(g_frame, 0, kInfoBytes);
    Put(0, info.number_, 4);
    Put(8, static_cast<uint32_t>(info.code_), 4);
    if (info.fault_ != 0 || (info.code_ > 0 && info.number_ != kSigChild)) {
        Put(16, info.fault_);
    } else {
        Put(16, info.source_, 4);
        if (info.code_ == kSiQueue || info.code_ == kSiMessageQueue) {
            Put(kQueuedValueOffset, info.value_);
        } else {
            Put(kQueuedValueOffset, info.status_, 4);
        }
    }
}

/**
 * @brief Reports whether the current stack pointer lies on an enabled alternate stack.
 * @param thread Calling thread.
 * @return True when nesting on an alternate stack.
 */
bool OnAlternateStack(const Thread& thread) noexcept {
    const SignalStack& stack = thread.signal_stack_;
    return stack.flags_ == 0 && stack.size_ != 0 && thread.frame_.stack_ > stack.address_ &&
           thread.frame_.stack_ - stack.address_ <= stack.size_;
}

/**
 * @brief Returns the fixed page reserved between mmap space and the heap or user stacks.
 * @param space User address space.
 * @return Executable trampoline location.
 */
uintptr_t Trampoline(const AddressSpace& space) noexcept {
    /*
     * Keep the ABI's trampoline address above its original heap break range.
     */
    return space.UserEnd() - kUserPage * 96;
}

}  // namespace

/**
 * @brief Installs the immutable EL0 signal-return entry in a reserved page.
 * @param space New image being prepared.
 * @param compatAbi Selects the compatibility or native syscall number.
 * @return True after mapping and writing the trampoline.
 */
bool InstallSignalTrampoline(AddressSpace& space, bool compatAbi) noexcept {
    const unsigned number =
        compatAbi ? kCompatSigreturn : static_cast<unsigned>(Syscall::SIGRETURN);
    const uint32_t  code[]  = {0xd2800008u | (number << 5), 0xd4000001u, 0xd4200000u};
    const uintptr_t address = Trampoline(space);
    return space.Map(address, 1, MemoryAccess::EXECUTE) &&
           space.Write(address, code, sizeof(code), true);
}

/**
 * @brief Copies a native and compatibility ABI siginfo_t to checked user storage.
 * @param space Address space owning the result.
 * @param output User destination address.
 * @param info Signal metadata to encode.
 * @return True when the complete record could be written.
 */
bool WriteUserSignalInfo(AddressSpace& space, uintptr_t output, const SignalInfo& info) noexcept {
    EncodeSignalInfo(info);
    return space.Write(output, g_frame, kInfoBytes);
}

/**
 * @brief Constructs a handler frame and preserves the interrupted floating-point state.
 * @param thread Thread chosen for signal delivery.
 * @param action Handler disposition.
 * @param info Signal metadata for siginfo_t.
 * @param savedMask Signal mask saved to ucontext.
 * @return True when the handler and restorer can run safely in EL0.
 */
bool EnterSignalHandler(
    Thread&             thread,
    const SignalAction& action,
    const SignalInfo&   info,
    uint64_t            savedMask) noexcept {
    AddressSpace&      space = thread.process_->space_;
    const bool         onAlt = OnAlternateStack(thread);
    const SignalStack& alt   = thread.signal_stack_;
    const bool         useAlt =
        !onAlt && alt.size_ != 0 && alt.flags_ == 0 && (action.flags_ & kSaOnStack) != 0;
    const uintptr_t top      = useAlt ? alt.address_ + alt.size_ : thread.frame_.stack_;
    const uintptr_t location = (top - kFrameBytes) & ~uintptr_t{15};
    const uintptr_t restorer = (action.flags_ & kSaRestorer) != 0 && action.restorer_ != 0
                                   ? action.restorer_
                                   : Trampoline(space);
    if (thread.signal_depth_ == sizeof(thread.signal_frames_) / sizeof(uintptr_t) ||
        top < kFrameBytes || ((useAlt || onAlt) && location < alt.address_) ||
        !space.Allows(location, kFrameBytes, MemoryAccess::READ_WRITE) ||
        !space.Allows(action.handler_, 4, MemoryAccess::EXECUTE) ||
        !space.Allows(restorer, 4, MemoryAccess::EXECUTE) || action.handler_ % 4 != 0 ||
        restorer % 4 != 0) {
        return false;
    }

    /*
     * Clear all padding imported on an earlier return. The register and
     * vector blocks are completely overwritten, including the end marker.
     */
    static_assert(kRegistersOffset + sizeof(thread.frame_.registers_) == kSpOffset);
    static_assert(kExtensions + 16 + sizeof(thread.fpsimd_.vectors_) == kUsedBytes - 8);
    EncodeSignalInfo(info);
    __builtin_memset(g_frame + kInfoBytes, 0, kFaultOffset - kInfoBytes);
    Put(kStatusOffset + 8, 0);
    Put(kUsedBytes - 8, 0);
    Put(kStackOffset, alt.address_);
    Put(kStackOffset + 8, onAlt ? kOnSignalStack : (alt.size_ == 0 ? kDisableSignalStack : 0), 4);
    Put(kStackOffset + 16, alt.size_);
    Put(kMaskOffset, savedMask);
    Put(kFaultOffset, info.fault_);
    __builtin_memcpy(
        g_frame + kRegistersOffset, thread.frame_.registers_, sizeof(thread.frame_.registers_));
    Put(kSpOffset, thread.frame_.stack_);
    Put(kPcOffset, thread.frame_.pc_);
    Put(kStatusOffset, thread.frame_.status_ & kUserNzcv);
    CaptureFpsimd(thread.fpsimd_);
    Put(kExtensions, kFpsimdMagic, 4);
    Put(kExtensions + 4, kFpsimdBytes, 4);
    Put(kExtensions + 8, thread.fpsimd_.fpsr_, 4);
    Put(kExtensions + 12, thread.fpsimd_.fpcr_, 4);
    __builtin_memcpy(
        g_frame + kExtensions + 16, thread.fpsimd_.vectors_, sizeof(thread.fpsimd_.vectors_));
    if (!space.Write(location, g_frame, sizeof(g_frame))) {
        return false;
    }

    thread.signal_frames_[thread.signal_depth_++] = location;
    thread.frame_.stack_                          = location;
    thread.frame_.pc_                             = action.handler_;
    thread.frame_.registers_[0]                   = info.number_;
    thread.frame_.registers_[1]                   = location;
    thread.frame_.registers_[2]                   = location + kInfoBytes;
    thread.frame_.registers_[30]                  = restorer;
    return true;
}

/**
 * @brief Restores a current signal context without accepting privileged processor state.
 * @param thread Thread returning from its signal handler.
 * @return True if the stack frame, EL0 PC, status and extension header are valid.
 */
bool ReturnFromSignal(Thread& thread) noexcept {
    const AddressSpace& space   = thread.process_->space_;
    const uintptr_t     current = thread.frame_.stack_;
    if (thread.signal_depth_ == 0 || current != thread.signal_frames_[thread.signal_depth_ - 1] ||
        !space.Allows(current, kFrameBytes, MemoryAccess::READ_ONLY) ||
        !space.Read(g_frame, current, kUsedBytes)) {
        return false;
    }

    const uintptr_t stack  = Get(kSpOffset);
    const uintptr_t pc     = Get(kPcOffset);
    const uint64_t  status = Get(kStatusOffset);
    if (stack % 16 != 0 || !space.IsUserStackPointer(stack) || pc % 4 != 0 ||
        !space.Allows(pc, 4, MemoryAccess::EXECUTE) || (status & ~kUserNzcv) != 0 ||
        Get(kExtensions, 4) != kFpsimdMagic || Get(kExtensions + 4, 4) != kFpsimdBytes ||
        Get(kExtensions + kFpsimdBytes) != 0) {
        return false;
    }

    thread.signal_depth_--;
    thread.signal_mask_   = Get(kMaskOffset) & ~kUnblockableSignals;
    thread.frame_.stack_  = stack;
    thread.frame_.pc_     = pc;
    thread.frame_.status_ = status;
    __builtin_memcpy(
        thread.frame_.registers_, g_frame + kRegistersOffset, sizeof(thread.frame_.registers_));
    __builtin_memcpy(
        thread.fpsimd_.vectors_, g_frame + kExtensions + 16, sizeof(thread.fpsimd_.vectors_));
    thread.fpsimd_.fpsr_ = Get(kExtensions + 8, 4);
    thread.fpsimd_.fpcr_ = Get(kExtensions + 12, 4);
    DiscardFpsimd(thread.fpsimd_);
    SwitchFpsimd(thread.fpsimd_);
    return true;
}

}  // namespace XOS::MiniOS::Detail

/**
 * @file thread.cc
 * @brief AArch64 clone and exit behavior used by static libpthread.
 */

#include "compat/aarch64/thread.h"

#include "abi/syscall.h"
#include "process/futex.h"
#include "process/ready-queue.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

constexpr uint64_t kShareProcess = 0x00010f00;  // VM, FS, FILES, SIGHAND, THREAD
constexpr uint64_t kSystemVSem   = 0x00040000;
constexpr uint64_t kSetTls       = 0x00080000;
constexpr uint64_t kParentTid    = 0x00100000;
constexpr uint64_t kClearTid     = 0x00200000;
constexpr uint64_t kDetached     = 0x00400000;  // Historical flag ignored by compatibility clone.
constexpr uint64_t kChildTid     = 0x01000000;
constexpr uint64_t kCloneFlags =
    kShareProcess | kSystemVSem | kSetTls | kParentTid | kClearTid | kDetached | kChildTid;

}  // namespace

/**
 * @brief Clones an EL0 thread into a fresh scheduler slot, without duplicating its process.
 * @param parent Running thread.
 * @param child Free scheduler slot.
 * @param tid New thread ID.
 * @param args Syscall arguments following the AArch64 compatibility order.
 * @return Positive TID or a negative ABI error.
 */
int CloneCompatThread(
    const Thread&   parent,
    Thread&         child,
    unsigned        tid,
    const uint64_t* args) noexcept {
    Process&       process = *parent.process_;
    const uint64_t flags   = args[0];
    if ((flags & kShareProcess) != kShareProcess || (flags & ~kCloneFlags) != 0 ||
        args[1] % 16 != 0) {
        return -kInvalid;
    }
    if (args[1] < 16 || !process.space_.Allows(args[1] - 16, 16, MemoryAccess::READ_WRITE) ||
        ((flags & kSetTls) != 0 && !process.space_.Allows(args[3], 1, MemoryAccess::READ_WRITE)) ||
        ((flags & (kClearTid | kChildTid)) != 0 &&
         !process.space_.Allows(args[4], 4, MemoryAccess::READ_WRITE)) ||
        ((flags & kParentTid) != 0 && !process.space_.PrepareWrite(args[2], 4)) ||
        ((flags & kChildTid) != 0 && !process.space_.PrepareWrite(args[4], 4))) {
        return -kFault;
    }

    child.ResetSlot();
    child.process_             = &process;
    child.id_                  = tid;
    child.frame_               = parent.frame_;
    child.frame_.stack_        = args[1];
    child.frame_.registers_[0] = 0;
    child.signal_mask_         = parent.signal_mask_;
    child.priority_            = parent.priority_;
    if ((flags & kSetTls) != 0) {
        child.frame_.tls_ = args[3];
    }
    if ((flags & kClearTid) != 0) {
        child.clear_tid_ = args[4];
    }
    if ((flags & kParentTid) != 0) {
        static_cast<void>(process.space_.WriteDirect(args[2], &tid, sizeof(tid)));
    }
    if ((flags & kChildTid) != 0) {
        static_cast<void>(process.space_.WriteDirect(args[4], &tid, sizeof(tid)));
    }
    CaptureFpsimd(child.fpsimd_);
    SetThreadState(child, ThreadState::RUNNABLE);
    return static_cast<int>(tid);
}

/**
 * @brief Clears the opted-in user TID word and wakes the futex joiner.
 * @param thread Exiting thread and owner of the clear address.
 * @return False if allocation failure prevents publishing exit to a writable TID word.
 */
bool ClearChildThreadId(Thread& thread) noexcept {
    AddressSpace&   space   = thread.process_->space_;
    const uintptr_t address = thread.clear_tid_;
    thread.clear_tid_       = 0;
    const int zero          = 0;
    if (address == 0 || !space.Allows(address, sizeof(zero), MemoryAccess::READ_WRITE)) {
        return true;
    }
    if (!space.ClearTidDirect(address) && !space.Write(address, &zero, sizeof(zero))) {
        return false;
    }
    WakeFutexJoiner(*thread.process_, address);
    return true;
}

}  // namespace XOS::MiniOS::Detail

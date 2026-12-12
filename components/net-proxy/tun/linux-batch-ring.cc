/**
 * @file linux-batch-ring.cc
 * @brief Manages synchronous completion of bounded io_uring batches on Linux TUN.
 */

#include "linux-batch-ring.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <new>

#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#if __has_include(<linux/io_uring.h>)
#include <linux/fs.h>
#include <linux/io_uring.h>
#endif

#if defined(IORING_SETUP_SUBMIT_ALL) && defined(SYS_io_uring_setup) && \
    defined(SYS_io_uring_register) && defined(SYS_io_uring_enter) && defined(__cpp_lib_atomic_ref)
#define XOS_NET_PROXY_HAVE_TUN_RING
#endif

namespace XOS::NetProxy::Detail {

/**
 * @brief Owns the kernel ring and one registered area shared by its fixed-buffer operations.
 */
struct LinuxBatchState {
#if defined(XOS_NET_PROXY_HAVE_TUN_RING)
    /**
     * @brief Kernel ring descriptor, automatically marked close-on-exec by io_uring_setup.
     */
    int descriptor_ = -1;

    /**
     * @brief Kernel-provided ring sizes, offsets and capabilities.
     */
    io_uring_params info_{};

    /**
     * @brief Mapped submission ring, completion ring, operation records and registered data.
     */
    void* submissions_ = MAP_FAILED;
    void* completions_ = MAP_FAILED;
    void* entries_     = MAP_FAILED;
    void* data_        = MAP_FAILED;

    /**
     * @brief Close the ring and unmap partially or fully initialized resources.
     */
    ~LinuxBatchState();

    /**
     * @brief Open and map the kernel ring, then register the private packet area.
     * @return True if every required resource was acquired.
     */
    [[nodiscard]] bool Initialize() noexcept;
#endif
};

#if defined(XOS_NET_PROXY_HAVE_TUN_RING)
namespace {

/**
 * @brief Fixed buffer size in bytes for one ring direction.
 */
constexpr auto kRegisteredSize = kLinuxBatchCapacity * kLinuxPacketCapacity;

/**
 * @brief Get a naturally aligned field or array from a kernel-provided offset.
 * @tparam Value Value stored at that offset.
 * @param mapping Base of the corresponding mapping.
 * @param offset Kernel-provided offset in bytes.
 * @return Pointer into mapped storage.
 */
template <typename Value>
Value* At(void* mapping, unsigned offset) noexcept {
    return reinterpret_cast<Value*>(static_cast<std::byte*>(mapping) + offset);
}

/**
 * @brief Unmap a successfully mapped region.
 * @param address Address returned by mmap, including the unmapped sentinel.
 * @param length Original mapped size in bytes.
 */
void Unmap(void* address, std::size_t length) noexcept {
    if (address != MAP_FAILED) {
        static_cast<void>(munmap(address, length));
    }
}

}  // namespace

/**
 * @brief Close the kernel reference and release userspace mappings.
 */
LinuxBatchState::~LinuxBatchState() {
    // Only fixed-buffer operations reference data_. The kernel retains the registered pages
    // for any outstanding operation even after closing the descriptor or unmapping this view.
    if (descriptor_ != -1) {
        static_cast<void>(close(descriptor_));
    }
    Unmap(submissions_, info_.sq_off.array + info_.sq_entries * sizeof(unsigned));
    Unmap(completions_, info_.cq_off.cqes + info_.cq_entries * sizeof(io_uring_cqe));
    Unmap(entries_, info_.sq_entries * sizeof(io_uring_sqe));
    Unmap(data_, kRegisteredSize);
}

/**
 * @brief Acquire a ring without a polling thread and with reliable completion accounting.
 * @return True with a registered private packet buffer for each submission slot.
 */
bool LinuxBatchState::Initialize() noexcept {
    info_.flags = IORING_SETUP_SUBMIT_ALL;
    descriptor_ = static_cast<int>(syscall(SYS_io_uring_setup, kLinuxBatchCapacity, &info_));
    if (descriptor_ == -1 || (info_.features & IORING_FEAT_NODROP) == 0) {
        return false;
    }

    constexpr int access = PROT_READ | PROT_WRITE;
    // The standard offsets also work when the kernel backs both queue mappings with one ring.
    submissions_ = mmap(
        nullptr,
        info_.sq_off.array + info_.sq_entries * sizeof(unsigned),
        access,
        MAP_SHARED,
        descriptor_,
        IORING_OFF_SQ_RING);
    completions_ = mmap(
        nullptr,
        info_.cq_off.cqes + info_.cq_entries * sizeof(io_uring_cqe),
        access,
        MAP_SHARED,
        descriptor_,
        IORING_OFF_CQ_RING);
    entries_ = mmap(
        nullptr,
        info_.sq_entries * sizeof(io_uring_sqe),
        access,
        MAP_SHARED,
        descriptor_,
        IORING_OFF_SQES);
    data_ = mmap(nullptr, kRegisteredSize, access, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (submissions_ == MAP_FAILED || completions_ == MAP_FAILED || entries_ == MAP_FAILED ||
        data_ == MAP_FAILED) {
        return false;
    }
    const iovec buffer{data_, kRegisteredSize};
    return syscall(SYS_io_uring_register, descriptor_, IORING_REGISTER_BUFFERS, &buffer, 1) == 0;
}
#endif

/**
 * @brief Leave optional ring resources unallocated until a batch can use them.
 */
LinuxBatchRing::LinuxBatchRing() noexcept = default;

/**
 * @brief Release registered storage and kernel resources.
 */
LinuxBatchRing::~LinuxBatchRing() = default;

/**
 * @brief Open the optional registered-buffer ring on first use.
 * @return True if allocation, setup and registration all succeeded.
 */
bool LinuxBatchRing::TryEnable() noexcept {
#if defined(XOS_NET_PROXY_HAVE_TUN_RING)
    if (!attempted_) {
        attempted_ = true;
        auto state = std::unique_ptr<LinuxBatchState>(new (std::nothrow) LinuxBatchState);
        if (state && state->Initialize()) {
            state_ = std::move(state);
        }
    }
#endif
    return static_cast<bool>(state_);
}

/**
 * @brief Get the writable storage pinned for a single slot.
 * @param index Index within the fixed batch capacity.
 * @param stride Reserved bytes between two successive packet slots.
 * @return Address of the slot after successful initialization.
 */
std::byte* LinuxBatchRing::GetBuffer(std::size_t index, std::size_t stride) const noexcept {
#if defined(XOS_NET_PROXY_HAVE_TUN_RING)
    return static_cast<std::byte*>(state_->data_) + index * stride;
#else
    static_cast<void>(index);
    static_cast<void>(stride);
    return nullptr;
#endif
}

/**
 * @brief Run a chain and collect results by submission index.
 * @param descriptor Nonblocking TUN descriptor that remains open.
 * @param lengths Byte count per registered buffer.
 * @param results Output completion for each operation.
 * @param stride Reserved bytes between two successive packet slots.
 * @param write Use write operations and cancel the suffix after any failed or short write.
 * @return Success, no native support without progress, or indeterminate submission state.
 */
std::error_code LinuxBatchRing::Submit(
    int                          descriptor,
    std::span<const std::size_t> lengths,
    std::span<int>               results,
    std::size_t                  stride,
    bool                         write) noexcept {
#if defined(XOS_NET_PROXY_HAVE_TUN_RING)
    const auto& state = *state_;
    const auto& info  = state.info_;
    const auto  count = static_cast<unsigned>(lengths.size());

    // The kernel owns the SQ head and CQ tail. This caller owns the other two indices.
    std::atomic_ref sqHead(*At<unsigned>(state.submissions_, info.sq_off.head));
    std::atomic_ref sqTail(*At<unsigned>(state.submissions_, info.sq_off.tail));
    std::atomic_ref cqHead(*At<unsigned>(state.completions_, info.cq_off.head));
    std::atomic_ref cqTail(*At<unsigned>(state.completions_, info.cq_off.tail));
    const auto      tail    = sqTail.load(std::memory_order_relaxed);
    const auto      head    = cqHead.load(std::memory_order_relaxed);
    const auto      sqMask  = *At<unsigned>(state.submissions_, info.sq_off.ring_mask);
    const auto      cqMask  = *At<unsigned>(state.completions_, info.cq_off.ring_mask);
    auto*           array   = At<unsigned>(state.submissions_, info.sq_off.array);
    auto*           entries = static_cast<io_uring_sqe*>(state.entries_);
    for (unsigned index = 0; index < count; ++index) {
        const auto slot  = (tail + index) & sqMask;
        auto&      entry = entries[slot];
        entry            = {};
        entry.opcode     = write ? IORING_OP_WRITE_FIXED : IORING_OP_READ_FIXED;
        // A short packet is normal on read. Soft links stop an unsuccessful write prefix.
        entry.flags     = index + 1 == count ? 0 : (write ? IOSQE_IO_LINK : IOSQE_IO_HARDLINK);
        entry.fd        = descriptor;
        entry.off       = static_cast<__u64>(-1);
        entry.addr      = reinterpret_cast<std::uintptr_t>(GetBuffer(index, stride));
        entry.len       = static_cast<unsigned>(lengths[index]);
        entry.rw_flags  = RWF_NOWAIT;
        entry.user_data = index;
        array[slot]     = slot;
    }
    sqTail.store(tail + count, std::memory_order_release);

    // Without SQPOLL only enter can submit these requests. An interrupted wait may already have
    // submitted the batch, so use the shared head to decide whether a resubmission is safe.
    for (;;) {
        const auto submitted = sqHead.load(std::memory_order_acquire) - tail;
        if (submitted != 0 && submitted != count) {
            break;
        }
        if (cqTail.load(std::memory_order_acquire) - head == count) {
            const auto* entries = At<io_uring_cqe>(state.completions_, info.cq_off.cqes);
            for (unsigned index = 0; index < count; ++index) {
                const auto& completion        = entries[(head + index) & cqMask];
                results[completion.user_data] = completion.res;
            }
            cqHead.store(head + count, std::memory_order_release);
            if ((results.front() == -EINVAL || results.front() == -EOPNOTSUPP ||
                 results.front() == -ENOSYS) &&
                std::all_of(results.begin(), results.end(), [](int completion) {
                    return completion < 0;
                })) {
                state_.reset();
                return std::make_error_code(std::errc::operation_not_supported);
            }
            return {};
        }
        const auto waiting = syscall(
            SYS_io_uring_enter,
            state.descriptor_,
            count - submitted,
            count,
            IORING_ENTER_GETEVENTS,
            nullptr,
            0);
        if (waiting < 0 && errno != EINTR) {
            if (sqHead.load(std::memory_order_acquire) == tail) {
                state_.reset();
                return std::make_error_code(std::errc::operation_not_supported);
            }
            break;
        }
    }
    state_.reset();
    return std::make_error_code(std::errc::state_not_recoverable);
#else
    static_cast<void>(descriptor);
    static_cast<void>(lengths);
    static_cast<void>(results);
    static_cast<void>(stride);
    static_cast<void>(write);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::NetProxy::Detail

/**
 * @file pty.cc
 * @brief Bounded Unix98 pseudoterminal queues and controlling sessions.
 */

#include "process/pty.h"

#include "kernel/frame-allocator.h"
#include "abi/file.h"
#include "abi/poll.h"
#include "abi/syscall.h"
#include "abi/terminal.h"
#include "process/pipe.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "process/foreground/thread.h"
#else
#include "process/process.h"
#include "process/task.h"
#include "process/thread.h"
#endif
#include "process/io-wait.h"
#include "process/pty-endpoint.h"
#include "process/terminal.h"
#include "process/terminal-state.h"

namespace XOS::MiniOS::Detail {

constexpr size_t kOutputCapacity = 4096;

/**
 * @brief One dynamically allocated master/slave pair.
 */
struct Pty {
    /**
     * @brief Line discipline attached to the slave.
     */
    Terminal line_;

    /**
     * @brief Unique master open description, possibly aliased across processes.
     */
    PtyEndpoint master_;

    /**
     * @brief Number of independently opened slave descriptions.
     */
    unsigned slaves_;

    /**
     * @brief Whether the slave is locked against opens.
     */
    bool locked_;

    /**
     * @brief Slave access mode for the system's single user and terminal group.
     */
    unsigned permissions_ = 0600;

    /**
     * @brief Whether a slave has opened since the master was allocated.
     */
    bool opened_;

    /**
     * @brief Head of the output queue visible to the master.
     */
    size_t head_;

    /**
     * @brief Bytes currently queued for the master.
     */
    size_t count_;

    /**
     * @brief Postprocessed terminal output.
     */
    uint8_t* output_;

    /**
     * @brief Sorted live device list. Numbers survive a master close while slaves remain.
     */
    unsigned number_;

    /**
     * @brief Next pseudo-terminal in the active list.
     */
    Pty* next_;

    /**
     * @brief Slot referencing this terminal for constant-time removal.
     */
    Pty** link_;
};

namespace {

using namespace Abi;

constexpr unsigned kSigHangup   = 1;
constexpr unsigned kSigContinue = 18;
constexpr unsigned kLargestEcho = 3;
constexpr unsigned kPtyOpenFlags =
    kAccessMask | kOpenNoCtty | kOpenCloseOnExec | kOpenCloseOnFork | kOpenNonblock | kOpenNoFollow;

constinit Pty*                          g_devices{};
constinit KernelObjectPool<Pty>         g_pairs;
constinit KernelObjectPool<PtyEndpoint> g_slaves;

/**
 * @brief Compares a pathname against a fixed prefix.
 * @param path Input path, including a terminating NUL.
 * @param prefix Prefix to match.
 * @return First byte after the prefix, or null on mismatch.
 */
const char* AfterPrefix(const char* path, const char* prefix) noexcept {
    while (*prefix != '\0' && *path == *prefix) {
        ++path;
        ++prefix;
    }
    return *prefix == '\0' ? path : nullptr;
}

/**
 * @brief Finds the device controlling a live session.
 * @param session Nonzero session ID.
 * @return Device or null when the session has no pseudoterminal.
 */
Pty* ControllingDevice(unsigned session) noexcept {
    for (auto* device = g_devices; device; device = device->next_) {
        if (session != 0 && device->line_.session_ == session) {
            return device;
        }
    }
    return nullptr;
}

/**
 * @brief Parses a numbered slave path without truncating overflowing numbers.
 * @param path Checked input path.
 * @param device Live device on a match, null for a missing unit.
 * @return True for the slave namespace, including malformed numbers.
 */
bool FindSlave(const char* path, Pty*& device) noexcept {
    if (const char* id = AfterPrefix(path, "/dev/pts/"); id != nullptr && *id != '\0') {
        unsigned index = 0;
        device         = nullptr;
        if (*id == '0' && id[1]) {
            return true;
        }
        for (; *id; ++id) {
            const unsigned digit = static_cast<unsigned>(*id - '0');
            if (digit > 9 || index > (UINT32_MAX - digit) / 10) {
                return true;
            }
            index = index * 10 + digit;
        }
        for (Pty* item = g_devices; item && item->number_ <= index; item = item->next_) {
            if (item->number_ == index) {
                device = item;
                break;
            }
        }
        return true;
    }
    return false;
}

/**
 * @brief Identifies the manager node separately from each numbered slave.
 * @param device Slave instance, or null for the manager node.
 * @return Character-device metadata with stable identity across aliases.
 */
FileInfo DeviceInfo(const Pty* device) noexcept {
    FileInfo info{};
    info.device_     = 0x104;
    info.inode_      = device ? 2 + device->number_ : 1;
    info.raw_        = device ? 0x10000 + device->number_ : 0x502;
    info.mode_       = 0020000 | (device ? device->permissions_ : 0666u);
    info.links_      = !device || device->master_.references_ ? 1 : 0;
    info.block_size_ = 1;
    return info;
}

/**
 * @brief Acquires a controlling terminal for a session leader.
 * @param device Destination terminal.
 * @param process Candidate session leader.
 * @return True when the caller controls the terminal.
 */
bool Attach(Pty& device, const Process& process) noexcept {
    if (device.line_.session_ == process.id_) {
        return true;
    }
    if (process.session_ != process.id_ || device.line_.session_ != 0 ||
        SerialSession() == process.session_ || ControllingDevice(process.session_) != nullptr ||
        device.master_.references_ == 0) {
        return false;
    }
    device.line_.session_    = process.session_;
    device.line_.foreground_ = process.group_;
    return true;
}

/**
 * @brief Detaches a terminal and signals its foreground group.
 * @param device Terminal whose session is ending.
 */
void Detach(Pty& device) noexcept {
    Terminal& line = device.line_;
    if (line.session_ != 0) {
        SignalTerminalGroup(line.session_, line.foreground_, kSigHangup);
        SignalTerminalGroup(line.session_, line.foreground_, kSigContinue);
        line.session_    = 0;
        line.foreground_ = 0;
    }
}

/**
 * @brief Appends one complete output sequence to the master queue.
 * @param context Destination device.
 * @param bytes Translated output bytes.
 * @param size Output sequence length.
 * @return True when the complete sequence fit.
 */
bool Emit(void* context, const uint8_t* bytes, size_t size) noexcept {
    auto& device = *static_cast<Pty*>(context);
    if (size > kOutputCapacity - device.count_) {
        return false;
    }
    for (size_t index = 0; index < size; ++index) {
        device.output_[(device.head_ + device.count_) % kOutputCapacity] = bytes[index];
        ++device.count_;
    }
    return true;
}

/**
 * @brief Returns whether input can be processed without losing its echo.
 * @param device Target device.
 * @return True when the slave line can accept another byte.
 */
bool CanWriteMaster(const Pty& device) noexcept {
    const unsigned echo = kLocalEcho | kLocalEchoNl;
    return LineAcceptsInput(device.line_) && ((device.line_.attributes_.local_ & echo) == 0 ||
                                              kOutputCapacity - device.count_ >= kLargestEcho);
}

/**
 * @brief Releases an endpoint at its final descriptor close.
 * @param description Open description whose references have reached zero.
 */
void ReleaseEndpoint(OpenDescription& description) noexcept {
    auto& endpoint = static_cast<PtyEndpoint&>(description);
    Pty&  device   = *endpoint.device_;
    if (description.kind_ == DescriptorKind::PTY_MASTER) {
        Detach(device);
    } else {
        --device.slaves_;
        g_slaves.Destroy(endpoint);
    }
    if (!device.master_.references_ && !device.slaves_) {
        *device.link_ = device.next_;
        if (device.next_) {
            device.next_->link_ = device.link_;
        }
        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(device.output_));
        g_pairs.Destroy(device);
    }
    WakeIo();
}

/**
 * @brief Installs a fresh endpoint with independent file status flags.
 * @param process Target descriptor table.
 * @param device Device backing the endpoint.
 * @param endpoint Available description slot.
 * @param kind Master or slave.
 * @param flags Open flags.
 * @return File descriptor or negative error.
 */
int OpenEndpoint(
    Process&       process,
    Pty&           device,
    PtyEndpoint&   endpoint,
    DescriptorKind kind,
    unsigned       flags) noexcept {
    static_cast<OpenDescription&>(endpoint) = {
        kind, 0, ReleaseEndpoint, flags & (kAccessMask | kOpenNonblock)};
    endpoint.device_ = &device;
    return ClaimDescriptor(process, endpoint, InheritanceFlags(flags));
}

/**
 * @brief Allocates an unused device and installs its locked master.
 * @param process Descriptor owner.
 * @param flags Master open flags.
 * @return File descriptor or negative error.
 */
int OpenMaster(Process& process, unsigned flags) noexcept {
    auto* device = g_pairs.Create();
    if (!device) {
        return -kNoMemory;
    }

    device->output_ = reinterpret_cast<uint8_t*>(ClaimKernelFrame());
    if (!device->output_) {
        g_pairs.Destroy(*device);
        return -kNoMemory;
    }

    const int fd =
        OpenEndpoint(process, *device, device->master_, DescriptorKind::PTY_MASTER, flags);
    if (fd < 0) {
        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(device->output_));
        g_pairs.Destroy(*device);
        return fd;
    }
    InitializeLine(device->line_, true);
    device->line_.emit_ = Emit;
    device->line_.sink_ = device;
    device->locked_     = true;
    Pty** link          = &g_devices;
    while (*link && (*link)->number_ == device->number_) {
        ++device->number_;
        link = &(*link)->next_;
    }
    device->next_ = *link;
    if (*link) {
        (*link)->link_ = &device->next_;
    }
    device->link_ = link;
    *link         = device;
    return fd;
}

/**
 * @brief Opens the slave with its own status flags and optional controlling session.
 * @param process Descriptor owner.
 * @param device Candidate device, or null for an unavailable path.
 * @param flags Slave open flags.
 * @return File descriptor or negative error.
 */
int OpenSlave(Process& process, Pty* device, unsigned flags) noexcept {
    if (device == nullptr || device->master_.references_ == 0) {
        return -kNoEntry;
    }
    if ((flags & ~kPtyOpenFlags) != 0 || (flags & kAccessMask) == kAccessMask) {
        return -kInvalid;
    }
    if (device->locked_) {
        return -kIo;
    }

    auto* endpoint = g_slaves.Create();
    if (!endpoint) {
        return -kNoMemory;
    }

    const int fd = OpenEndpoint(process, *device, *endpoint, DescriptorKind::PTY_SLAVE, flags);
    if (fd < 0) {
        g_slaves.Destroy(*endpoint);
        return fd;
    }
    ++device->slaves_;
    device->opened_ = true;
    if ((flags & kOpenNoCtty) == 0) {
        static_cast<void>(Attach(*device, process));
    }
    WakeIo();
    return fd;
}

/**
 * @brief Reads the postprocessed output pending for the master.
 * @param device Source terminal.
 * @param space Caller address space.
 * @param output User destination.
 * @param size Requested bytes.
 * @param wait Error or wait marker when the queue is empty.
 * @return Byte count, negative error or I/O wait marker.
 */
int64_t
ReadMaster(Pty& device, AddressSpace& space, uintptr_t output, size_t size, int wait) noexcept {
    if (device.count_ == 0) {
        return device.opened_ && device.slaves_ == 0 ? -kIo : wait;
    }

    const size_t length    = size < device.count_ ? size : device.count_;
    const size_t untilWrap = kOutputCapacity - device.head_;
    const size_t first     = length < untilWrap ? length : untilWrap;
    if (!space.PrepareWrite(output, length) ||
        !space.WriteDirect(output, device.output_ + device.head_, first) ||
        (first < length && !space.WriteDirect(output + first, device.output_, length - first))) {
        return -kFault;
    }

    device.head_ = (device.head_ + length) % kOutputCapacity;
    device.count_ -= length;
    return length;
}

/**
 * @brief Processes outgoing master bytes as terminal input.
 * @param device Destination terminal.
 * @param space Caller address space.
 * @param input User buffer.
 * @param size Requested bytes.
 * @param wait Error or wait marker when no input can be queued.
 * @return Bytes processed, negative error or I/O wait marker.
 */
int64_t
WriteMaster(Pty& device, AddressSpace& space, uintptr_t input, size_t size, int wait) noexcept {
    if (device.opened_ && device.slaves_ == 0) {
        return -kIo;
    }
    uint8_t      bytes[256];
    const size_t length = size < sizeof(bytes) ? size : sizeof(bytes);
    if (!space.Read(bytes, input, length)) {
        return -kFault;
    }
    size_t index = 0;
    while (index < length && CanWriteMaster(device)) {
        ReceiveLineByte(device.line_, bytes[index++]);
    }
    return index == 0 ? wait : static_cast<int64_t>(index);
}

}  // namespace

/**
 * @brief Resolves a device path independently of the slave's open lock.
 * @param session Caller session for the controlling terminal alias.
 * @param path Checked device name.
 * @param output Metadata for an existing terminal.
 * @return One if found, zero for unrelated paths or a negative error for a missing unit.
 */
int InspectPtyDevice(unsigned session, const char* path, FileInfo& output) noexcept {
    if (const char* end = AfterPrefix(path, "/dev/ptmx"); end && !*end) {
        output = DeviceInfo(nullptr);
        return 1;
    }
    Pty* device = nullptr;
    if (const char* end = AfterPrefix(path, "/dev/tty"); end && !*end) {
        device = ControllingDevice(session);
    } else if (!FindSlave(path, device)) {
        return 0;
    }
    if (!device || !device->master_.references_) {
        return -kNoEntry;
    }

    output = DeviceInfo(device);
    return 1;
}

/**
 * @brief Returns the same device identity through duplicated and inherited handles.
 * @param file Open descriptor for a pseudoterminal endpoint.
 * @return Character-device metadata.
 */
FileInfo DescribePty(const OpenDescription& file) noexcept {
    return DeviceInfo(
        file.kind_ == DescriptorKind::PTY_MASTER ? nullptr
                                                 : static_cast<const PtyEndpoint&>(file).device_);
}

/**
 * @brief Opens a Unix98 pseudoterminal device or reports an unrelated path.
 * @param process Descriptor owner.
 * @param path Absolute candidate path.
 * @param flags Open flags.
 * @param result Descriptor or negative error for a recognized path.
 * @return True for a recognized device path.
 */
bool OpenPtyDevice(Process& process, const char* path, unsigned flags, int& result) noexcept {
    if (const char* end = AfterPrefix(path, "/dev/ptmx"); end != nullptr && *end == '\0') {
        result = (flags & ~kPtyOpenFlags) != 0 || (flags & kAccessMask) == kAccessMask
                     ? -kInvalid
                     : OpenMaster(process, flags);
        return true;
    }
    Pty* device;
    if (FindSlave(path, device)) {
        result = OpenSlave(process, device, flags);
        return true;
    }
    if (const char* end = AfterPrefix(path, "/dev/tty"); end != nullptr && *end == '\0') {
        device = ControllingDevice(process.session_);
        result = device == nullptr ? -kNoDevice : OpenSlave(process, device, flags | kOpenNoCtty);
        return true;
    }

    return false;
}

/**
 * @brief Transfers data through a master or slave descriptor.
 * @param thread Calling thread and user address space.
 * @param args Descriptor number, user buffer and byte count.
 * @param reading True for read, false for write.
 * @param vectors Optional scatter destinations for a terminal read.
 * @param entries Number of scatter destinations, zero for scalar I/O.
 * @return Byte count, negative error or I/O wait marker.
 */
int64_t TransferPty(
    Thread&          thread,
    const uint64_t*  args,
    bool             reading,
    const IoVectors* vectors,
    unsigned         entries) noexcept {
    Process&       process  = *thread.process_;
    const auto&    endpoint = static_cast<const PtyEndpoint&>(*process.descriptors_[args[0]].Get());
    const unsigned access   = endpoint.status_ & kAccessMask;
    if (access == (reading ? kWriteOnly : kReadOnly)) {
        return -kBadDescriptor;
    }
    if (args[2] == 0) {
        return 0;
    }
    Pty&       device      = *endpoint.device_;
    const bool nonblocking = (endpoint.status_ & kOpenNonblock) != 0;
    const int  wait        = nonblocking ? -kAgain : kWaitForIo;
    const bool hungUp      = device.master_.references_ == 0;
    int64_t    result;
    if (endpoint.kind_ == DescriptorKind::PTY_MASTER) {
        result = reading ? ReadMaster(device, process.space_, args[1], args[2], wait)
                         : WriteMaster(device, process.space_, args[1], args[2], wait);
    } else if (reading) {
        result = ReadLineInput(
            device.line_, thread, args[1], args[2], nonblocking, hungUp, vectors, entries);
    } else {
        result =
            hungUp ? -kIo : WriteLineOutput(device.line_, thread, args[1], args[2], nonblocking);
    }
    if (result > 0 || (reading && result == 0)) {
        WakeIo();
    }
    return result;
}

/**
 * @brief Returns pending read, write and hangup events for a pseudoterminal descriptor.
 * @param description Master or slave open description.
 * @return Poll event bits.
 */
uint16_t PtyEvents(const OpenDescription& description) noexcept {
    const auto& endpoint = static_cast<const PtyEndpoint&>(description);
    const Pty&  device   = *endpoint.device_;
    if (endpoint.kind_ == DescriptorKind::PTY_MASTER) {
        const bool hungUp = device.opened_ && device.slaves_ == 0;
        return (device.count_ != 0 ? kPollReadMask : 0) | (hungUp ? kPollHangup : 0) |
               (!hungUp && CanWriteMaster(device) ? kPollWriteMask : 0);
    }
    const bool hungUp = device.master_.references_ == 0;
    return (LineReadable(device.line_) ? kPollReadMask : 0) | (hungUp ? kPollHangup : 0) |
           (!hungUp && !device.line_.stopped_ && device.count_ < kOutputCapacity - 1
                ? kPollWriteMask
                : 0);
}

/**
 * @brief Handles pseudoterminal and shared line ioctls.
 * @param thread Calling thread.
 * @param description Pseudoterminal open description.
 * @param request Terminal ioctl number.
 * @param value User pointer or immediate value.
 * @return Ioctl result, negative error or I/O wait marker.
 */
int64_t ControlPty(
    Thread&                thread,
    const OpenDescription& description,
    uint64_t               request,
    uintptr_t              value) noexcept {
    const auto& endpoint = static_cast<const PtyEndpoint&>(description);
    Process&    process  = *thread.process_;
    Pty&        device   = *endpoint.device_;
    const bool  master   = endpoint.kind_ == DescriptorKind::PTY_MASTER;
    if (request == kTtyIdentity) {
        const int id = master ? kMasterIdentity : static_cast<int>(device.number_);
        return process.space_.Write(value, &id, sizeof(id)) ? 0 : -kFault;
    }
    if (request == kTtySetControlling) {
        return !master && value == 0 && Attach(device, process) ? 0 : -kPermission;
    }
    if (master) {
        switch (request) {
        case kTtyGrant:     device.permissions_ = 0620; return 0;
        case kTtyPtyNumber: {
            const unsigned number = device.number_;
            return process.space_.Write(value, &number, sizeof(number)) ? 0 : -kFault;
        }
        case kTtyPtyLock: {
            int locked;
            if (!process.space_.Read(&locked, value, sizeof(locked))) {
                return -kFault;
            }

            device.locked_ = locked != 0;
            return 0;
        }
        case kTtyPtyPeer:
            return value <= UINT32_MAX ? OpenSlave(process, &device, value) : -kInvalid;
        case kTtyBytes: {
            const int bytes = static_cast<int>(device.count_);
            return process.space_.Write(value, &bytes, sizeof(bytes)) ? 0 : -kFault;
        }
        default: break;
        }
    }
    const int64_t result = ControlLine(device.line_, thread, request, value, master);
    if (result == 0 && request == kTcFlush && value != 0) {
        device.count_ = 0;
        WakeIo();
    }
    return result;
}

/**
 * @brief Releases the controlling pseudoterminal when its session leader exits.
 * @param leader Exiting process ID.
 */
void ReleasePtySession(unsigned leader) noexcept {
    if (Pty* device = ControllingDevice(leader); device != nullptr) {
        Detach(*device);
    }
}

}  // namespace XOS::MiniOS::Detail

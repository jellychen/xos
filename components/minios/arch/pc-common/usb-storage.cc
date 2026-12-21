/**
 * @file usb-storage.cc
 * @brief Polled UHCI root port, USB bulk-only transport and SCSI disk commands.
 */

#include "arch/pc-common/usb-storage.h"
#include "arch/pc-common/pci.h"
#include "arch/foreground-clock.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * All DMA memory is permanently identity mapped below 4 GiB on the PC boards.
 * Keep hardware-owned queue state apart from the software transfer counters.
 */
alignas(4096) constinit uint32_t g_frames[1024]{};
alignas(64) constinit volatile uint32_t g_queue[2]{};
alignas(4096) constinit volatile uint32_t g_packets[64][4]{};
alignas(512) constinit uint8_t g_data[512]{};
alignas(64) constinit uint8_t g_command[32]{};
alignas(64) constinit uint8_t g_status[16]{};

constinit uint16_t g_port{};
constinit unsigned g_socket{};
constinit unsigned g_address{};
constinit unsigned g_control = 8;
constinit uint32_t g_tag{};
constinit uint32_t g_base{};
constinit uint32_t g_count{};
constinit bool     g_probed{};

constexpr unsigned kIn    = 0x69;
constexpr unsigned kOut   = 0xe1;
constexpr unsigned kSetup = 0x2d;

/**
 * @brief One bulk pipe and its persistent data-toggle state.
 */
struct Endpoint {
    /**
     * @brief Endpoint number without the direction bit.
     */
    unsigned number_;

    /**
     * @brief Maximum payload from the selected interface descriptor.
     */
    unsigned bytes_;

    /**
     * @brief Next DATA0 or DATA1 PID.
     */
    unsigned toggle_;
};

constinit Endpoint g_in{};
constinit Endpoint g_out{};

/**
 * @brief Reads a register relative to the selected UHCI I/O base.
 */
uint16_t Read(unsigned offset) noexcept {
    uint16_t value;
    asm volatile("inw %1, %0"
                 : "=a"(value)
                 : "d"(static_cast<uint16_t>(g_port + offset))
                 : "memory");
    return value;
}

/**
 * @brief Writes a register without disturbing adjacent status bits.
 */
void Write(unsigned offset, uint16_t value) noexcept {
    asm volatile("outw %0, %1"
                 :
                 : "a"(value), "d"(static_cast<uint16_t>(g_port + offset))
                 : "memory");
}

/**
 * @brief Bounds reset and enable intervals using the PC board's 100 MHz HPET.
 */
void Delay(unsigned millis) noexcept {
    const auto start = BoardCounter();
    while (BoardCounter() - start < millis * 100000u) {
        asm volatile("pause");
    }
}

/**
 * @brief Preserves the user execution budget across polling for hardware completion.
 */
class DeviceWait {
public:

    /**
     * @brief Records the remaining ticks without changing the interrupt mask.
     */
    DeviceWait() noexcept : ticks_(PauseUsbTimer()) {
    }

    /**
     * @brief Reinstates the original count on success, timeout or disconnect.
     */
    ~DeviceWait() noexcept {
        ResumeUsbTimer(ticks_);
    }

private:

    /**
     * @brief Remaining ticks of the one-shot application timer.
     */
    uint16_t ticks_;
};

/**
 * @brief Enqueues one bounded transfer as a depth-first chain of packets.
 * @param pid SETUP, IN or OUT token.
 * @param pipe Pipe including its next data toggle.
 * @param buffer Identity-mapped persistent storage.
 * @param length Exact payload size, zero for a control status packet.
 * @return True only after each packet completed without a short transfer.
 */
bool Transfer(unsigned pid, Endpoint& pipe, uint8_t* buffer, unsigned length) noexcept {
    unsigned packets = 0;
    unsigned offset  = 0;
    unsigned toggle  = pipe.toggle_;
    do {
        if (packets == 64 || !pipe.bytes_) {
            return false;
        }
        const unsigned left  = length - offset;
        const unsigned size  = left < pipe.bytes_ ? left : pipe.bytes_;
        auto*          entry = g_packets[packets++];
        offset += size;
        entry[0] =
            offset == length
                ? 1u
                : static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_packets) + packets * 16) | 4u;
        entry[1] = (3u << 27) | (1u << 23) | 0x7ff;
        entry[2] =
            pid | (g_address << 8) | (pipe.number_ << 15) | (toggle << 19) | ((size - 1u) << 21);
        entry[3] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(buffer));
        buffer += size;
        toggle ^= 1;
    } while (offset < length);

    const auto start = BoardCounter();
    __atomic_store_n(
        &g_queue[1],
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_packets)),
        __ATOMIC_RELEASE);
    while (!(__atomic_load_n(&g_queue[1], __ATOMIC_ACQUIRE) & 1)) {
        if ((Read(2) & 0x38) || BoardCounter() - start > 50000000u) {
            Write(0, 0);
            g_count = 0;
            return false;
        }
        asm volatile("pause");
    }
    for (unsigned i = 0; i < packets; ++i) {
        const uint32_t status = g_packets[i][1];
        if ((status & 0x00fe0000) || (status & 0x7ff) != (g_packets[i][2] >> 21)) {
            return false;
        }
    }
    pipe.toggle_ = toggle;
    return true;
}

/**
 * @brief Sends a standard device request with optional inbound data.
 * @return True after the opposite-direction DATA1 status stage completes.
 */
bool Control(unsigned request, unsigned value, unsigned length) noexcept {
    g_command[0] = length ? 128 : 0;
    g_command[1] = request;
    g_command[2] = value;
    g_command[3] = value >> 8;
    g_command[4] = g_command[5] = 0;
    g_command[6]                = length;
    g_command[7]                = length >> 8;
    Endpoint pipe{0, g_control, 0};
    if (!Transfer(kSetup, pipe, g_command, 8) || (length && !Transfer(kIn, pipe, g_data, length))) {
        return false;
    }
    pipe.toggle_ = 1;
    return Transfer(length ? kOut : kIn, pipe, g_command, 0);
}

/**
 * @brief Selects alternate setting zero of a SCSI transparent bulk-only interface.
 * @return True after assigning address one and selecting both bulk endpoints.
 */
bool Configure() noexcept {
    if (!Control(6, 0x100, 8) || g_data[1] != 1) {
        return false;
    }
    g_control = g_data[7];
    if ((g_control != 8 && g_control != 16 && g_control != 32 && g_control != 64) ||
        !Control(5, 1, 0)) {
        return false;
    }
    Delay(3);
    g_address = 1;
    if (!Control(6, 0x200, 9)) {
        return false;
    }
    const unsigned total = g_data[2] + 256u * g_data[3];
    if (total < 9 || total > sizeof(g_data) || !Control(6, 0x200, total) || g_data[1] != 2) {
        return false;
    }
    bool storage = false;
    for (unsigned i = 0; i + 2 <= total; i += g_data[i]) {
        const auto* desc = g_data + i;
        if (desc[0] < 2 || desc[0] > total - i) {
            return false;
        }
        if (desc[1] == 4) {
            storage = desc[0] >= 9 && !desc[3] && desc[5] == 8 && desc[6] == 6 && desc[7] == 0x50;
            g_in    = {};
            g_out   = {};
        } else if (storage && desc[1] == 5 && desc[0] >= 7 && (desc[3] & 3) == 2) {
            const unsigned size = desc[4] + 256u * desc[5];
            if ((size != 8 && size != 16 && size != 32 && size != 64) || !(desc[2] & 15)) {
                return false;
            }
            auto& pipe = (desc[2] & 128) ? g_in : g_out;
            pipe       = {desc[2] & 15u, size, 0};
            if (g_in.number_ && g_out.number_) {
                return Control(9, g_data[5], 0);
            }
        }
    }
    return false;
}

/**
 * @brief Wraps a single-LUN SCSI command and verifies its completion tag and residue.
 * @param op Command opcode.
 * @param sector Address for a single-block transfer.
 * @param length Bytes in the optional data phase.
 * @return True for a successful command with no residual data.
 */
bool Scsi(uint8_t op, uint32_t sector, unsigned length) noexcept {
    __builtin_memset(g_command, 0, sizeof(g_command));
    const uint32_t tag = ++g_tag;
    __builtin_memcpy(g_command, "USBC", 4);
    __builtin_memcpy(g_command + 4, &tag, 4);
    __builtin_memcpy(g_command + 8, &length, 4);
    g_command[12] = op == 0x2a ? 0 : 128;
    g_command[14] = op < 0x20 ? 6 : 10;
    g_command[15] = op;
    if (op == 0x28 || op == 0x2a) {
        const auto address = __builtin_bswap32(sector);
        __builtin_memcpy(g_command + 17, &address, 4);
        g_command[23] = 1;
    } else if (op == 3 || op == 0x12) {
        g_command[19] = length;
    }
    if (!Transfer(kOut, g_out, g_command, 31) ||
        (length && !(op == 0x2a ? Transfer(kOut, g_out, g_data, length)
                                : Transfer(kIn, g_in, g_data, length))) ||
        !Transfer(kIn, g_in, g_status, 13)) {
        return false;
    }
    uint32_t signature;
    uint32_t echo;
    __builtin_memcpy(&signature, g_status, 4);
    __builtin_memcpy(&echo, g_status + 4, 4);
    return signature == 0x53425355 && echo == tag &&
           !(g_status[8] | g_status[9] | g_status[10] | g_status[11] | g_status[12]);
}

/**
 * @brief Selects an unpartitioned filesystem or the first supported primary MBR entry.
 * @return False for invalid bounds, protective MBRs or unsupported partitions.
 */
bool SelectVolume() noexcept {
    if (!Scsi(0x28, 0, 512)) {
        return false;
    }

    /*
     * A volume boot record shares the MBR signature. Prefer a valid BPB or
     * exFAT identifier to partition-like bytes in its bootstrap area.
     */
    if (g_data[510] != 0x55 || g_data[511] != 0xaa ||
        (!g_data[11] && g_data[12] == 2 && g_data[13] && g_data[16]) ||
        (g_data[3] == 'E' && g_data[4] == 'X' && g_data[5] == 'F' && g_data[6] == 'A' &&
         g_data[7] == 'T' && g_data[8] == ' ' && g_data[9] == ' ' && g_data[10] == ' ')) {
        return true;
    }
    for (unsigned slot = 0; slot < 4; ++slot) {
        const uint8_t* entry = g_data + 446 + slot * 16;
        const uint8_t  type  = entry[4];
        if (!type) {
            continue;
        }
        if ((entry[0] & 0x7f) || type == 0xee) {
            return false;
        }
        if (type != 1 && type != 4 && type != 6 && type != 7 && type != 11 && type != 12 &&
            type != 14 && type != 0x83) {
            continue;
        }
        uint32_t first;
        uint32_t count;
        __builtin_memcpy(&first, entry + 8, 4);
        __builtin_memcpy(&count, entry + 12, 4);
        if (!first || first >= g_count || !count || count > g_count - first) {
            return false;
        }
        g_base  = first;
        g_count = count;
        return true;
    }
    return false;
}

/**
 * @brief Initializes one UHCI root device, rejecting low-speed ports and unsupported media.
 */
bool Start() noexcept {
    g_port = FindUhciPort();
    if (!g_port) {
        return false;
    }
    Write(0, 0);
    Write(0, 2);
    Delay(3);
    if (Read(0) & 2) {
        return false;
    }
    g_queue[0] = 1;
    g_queue[1] = 1;
    for (auto& frame : g_frames) {
        frame = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_queue)) | 2;
    }
    Write(4, 0);
    Write(6, 0);
    asm volatile("outl %0, %1"
                 :
                 : "a"(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_frames))),
                   "d"(static_cast<uint16_t>(g_port + 8))
                 : "memory");
    Write(2, 0x3f);
    Write(0, 0xc1);
    g_socket = (Read(16) & 1) ? 16 : 18;
    if ((Read(g_socket) & 0x101) != 1) {
        return false;
    }
    Write(g_socket, 0x200);
    Delay(55);
    Write(g_socket, 0x0a);
    Delay(12);
    Write(g_socket, 0x0e);
    Delay(10);
    if ((Read(g_socket) & 5) != 5 || !Configure() || !Scsi(0x12, 0, 36)) {
        return false;
    }
    for (unsigned retry = 0; retry < 4; ++retry) {
        if (Scsi(0, 0, 0)) {
            break;
        }
        if (!Scsi(3, 0, 18)) {
            return false;
        }
        Delay(10);
    }
    if (!Scsi(0x25, 0, 8)) {
        return false;
    }
    uint32_t last;
    uint32_t size;
    __builtin_memcpy(&last, g_data, 4);
    __builtin_memcpy(&size, g_data + 4, 4);
    g_count = __builtin_bswap32(last) + 1;
    return g_count && __builtin_bswap32(size) == 512 && SelectVolume();
}

}  // namespace

uint32_t UsbCapacity() noexcept {
    if (!g_probed) {
        const DeviceWait wait;
        g_probed = true;
        if (!Start()) {
            g_count = 0;
            if (g_port) {
                Write(0, 0);
            }
        }
    }
    if (g_count && (Read(g_socket) & 7) != 5) {
        Write(0, 0);
        g_count = 0;
    }
    return g_count;
}

bool UsbSector(uint32_t sector, uint8_t* bytes, bool write) noexcept {
    const DeviceWait wait;
    if (sector >= UsbCapacity()) {
        return false;
    }
    if (write) {
        __builtin_memcpy(g_data, bytes, 512);
    }
    if (!Scsi(write ? 0x2a : 0x28, g_base + sector, 512)) {
        return false;
    }
    if (!write) {
        __builtin_memcpy(bytes, g_data, 512);
    }
    return true;
}

bool UsbFlush() noexcept {
    const DeviceWait wait;
    return UsbCapacity() && Scsi(0x35, 0, 0);
}

}  // namespace XOS::MiniOS::Detail

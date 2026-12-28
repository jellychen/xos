/**
 * @file foreground.cc
 * @brief Checks hardware user isolation and fault recovery through native ELF entry points.
 */

#include "arch/foreground.h"
#include "descriptor-parity.h"
#include "rename-parity.h"
#include "abi/file.h"
#include "abi/poll.h"
#include "user/foreground-call.h"

namespace {

using namespace XOS::MiniOS::Abi;
using XOS::MiniOS::User::InvokeForeground;

#if defined(MINIOS_PROBE_CHECKS)
constinit volatile uint32_t g_zero;
constinit volatile uint32_t g_initial = 42;
#endif
#if defined(MINIOS_PROBE_NOEXEC)
#if defined(__thumb__)
[[gnu::section(".data.probe")]] constinit volatile uint16_t g_instruction = 0x4770;  // bx lr
#elif defined(__riscv)
[[gnu::section(".data.probe")]] constinit volatile uint32_t g_instruction = 0x00008067;
#elif defined(__arm__)
[[gnu::section(".data.probe")]] constinit volatile uint32_t g_instruction = 0xe12fff1e;  // bx lr
#else
[[gnu::section(".data.probe")]] constinit volatile uint8_t g_instruction = 0xc3;  // ret
#endif
#endif

/**
 * @brief Exits through the native foreground gate.
 * @param status Status to report to the kernel shell.
 */
[[maybe_unused, noreturn]] void Exit(unsigned status) noexcept {
    InvokeForeground(Syscall::EXIT_PROCESS, status, 0, 0);
    __builtin_unreachable();
}

#if defined(MINIOS_PROBE_THREADS)
constinit unsigned g_started[3];
constinit unsigned g_release;

/**
 * @brief Requires timer preemption before the main thread can release the barrier.
 * @param index Distinct stack marker and barrier slot.
 */
[[noreturn]] void Worker(uintptr_t index) noexcept {
    if (errno || close(-1) != -1 || errno != EBADF) {
        Exit(46);
    }
    errno                     = static_cast<int>(index) + 100;
    volatile uintptr_t marker = index + 91;
    const auto         id     = InvokeForeground(Syscall::GETTID, 0, 0, 0);
    if (index < 3) {
        __atomic_store_n(&g_started[index], 1u, __ATOMIC_RELEASE);
        while (!__atomic_load_n(&g_release, __ATOMIC_ACQUIRE)) {
            asm volatile("" ::: "memory");
        }

        /*
         * These threads existed before the main thread changed directory.
         */
        if (!XOS::MiniOS::Benchmark::AtDirectory("/bin") ||
            !XOS::MiniOS::Benchmark::ObserveReplacement(index == 0)) {
            Exit(48);
        }
    }
    for (unsigned i = 0; i < 64; ++i) {
        if (InvokeForeground(Syscall::YIELD, 0, 0, 0) ||
            InvokeForeground(Syscall::GETTID, 0, 0, 0) != id || marker != index + 91 ||
            errno != static_cast<int>(index) + 100) {
            Exit(40);
        }
    }
    InvokeForeground(Syscall::EXIT_THREAD, marker, 0, 0);
    __builtin_unreachable();
}
#endif

#if defined(MINIOS_PROBE_PARALLEL) || defined(MINIOS_PROBE_COMPUTE)
#if defined(MINIOS_PROBE_COMPUTE)
constexpr unsigned kIterations = 131072;
#else
constexpr unsigned kIterations = 8192;
#endif

#include "smp-work.h"

int YieldCpu() noexcept {
    return InvokeForeground(Syscall::YIELD, 0, 0, 0);
}

constinit unsigned g_seen;
constinit unsigned g_done;

/**
 * @brief Run independent arithmetic with an exact modular result on each stack.
 */
[[noreturn]] void Compute(uintptr_t index) noexcept {
    const auto id = InvokeForeground(Syscall::GETTID, 0, 0, 0);
    if (id != static_cast<intptr_t>(index + 2)) {
        Exit(70);
    }
    const auto value =
        RunSlices(index, kIterations, &g_seen, XOS::MiniOS::User::ForegroundCpu, YieldCpu);
    if (InvokeForeground(Syscall::GETPID, 0, 0, 0) != 1) {
        Exit(71);
    }
    __atomic_fetch_add(&g_done, 1u, __ATOMIC_RELEASE);
    InvokeForeground(Syscall::EXIT_THREAD, value, 0, 0);
    __builtin_unreachable();
}
#elif defined(MINIOS_PROBE_MIGRATE)
constinit unsigned g_observedWorker;

/**
 * @brief Requires a complete timer-driven round trip even after a missed first slice.
 * @param marker Stack value to preserve while running on both CPUs.
 */
[[noreturn]] void Migrate(uintptr_t marker) noexcept {
    volatile uintptr_t saved = marker;
    /*
     * First observe the boot CPU. A secondary slice that ends before the
     * first CPU read must not be the only chance to observe a worker.
     */
    while (XOS::MiniOS::User::ForegroundCpu()) {
        asm volatile("" ::: "memory");
    }
    while (!XOS::MiniOS::User::ForegroundCpu()) {
        asm volatile("" ::: "memory");
    }
    __atomic_store_n(&g_observedWorker, 1u, __ATOMIC_RELEASE);
    while (XOS::MiniOS::User::ForegroundCpu()) {
        asm volatile("" ::: "memory");
    }
    InvokeForeground(Syscall::EXIT_THREAD, saved, 0, 0);
    __builtin_unreachable();
}
#elif defined(MINIOS_PROBE_REMOTE)
/**
 * @brief Reads a forbidden address after observing execution on a worker.
 * @param unused Ignored thread argument.
 */
[[noreturn]] void Fault([[maybe_unused]] uintptr_t unused) noexcept {
    /*
     * A timer may return the first slice before it executes the CPU read.
     * Recheck on subsequent slices instead of spinning on the first result.
     */
    while (!XOS::MiniOS::User::ForegroundCpu()) {
        asm volatile("" ::: "memory");
    }
    Exit(*reinterpret_cast<const volatile uint8_t*>(MINIOS_PROBE_KERNEL));
}
#endif

}  // namespace

/**
 * @brief Exercises one loader, syscall or isolation condition in user mode.
 */
extern "C" [[noreturn]] void _start() noexcept {
#if defined(MINIOS_PROBE_CHECKS)
    using namespace XOS::MiniOS::Detail;
    static constexpr char report[] = "foreground: data, zero fill and syscall validation OK\n";
    constexpr uintptr_t   guard =
        kForegroundBase + (kForegroundStackFirstPage - 1) * kForegroundPageBytes;
    constexpr uintptr_t top     = kForegroundBase + kForegroundPageCount * kForegroundPageBytes;
    const uintptr_t     address = reinterpret_cast<uintptr_t>(report);
    if (g_zero != 0 || g_initial != 42 ||
        InvokeForeground(Syscall::WRITE, 1, MINIOS_PROBE_KERNEL, 1) != -kFault ||
        InvokeForeground(Syscall::WRITE, 1, guard, 1) != -kFault ||
        InvokeForeground(Syscall::WRITE, 1, top - 1, 2) != -kFault ||
        InvokeForeground(Syscall::WRITE, 1, address, UINTPTR_MAX) != -kFault ||
        InvokeForeground(Syscall::WRITE, 0, address, 1) != -kBadDescriptor ||
        InvokeForeground(static_cast<Syscall>(255), 0, 0, 0) != -kNotImplemented) {
        Exit(9);
    }
    const auto rom  = reinterpret_cast<uintptr_t>("/bin/shared-data");
    const auto path = reinterpret_cast<uintptr_t>("/probe");
    char       bytes[32]{};
    const auto buffer = reinterpret_cast<uintptr_t>(bytes);
    if (InvokeForeground(Syscall::OPEN, guard, 0, 0) != -kFault ||
        InvokeForeground(Syscall::OPEN, rom, kWriteOnly, 0) != -kReadOnlyFs ||
        InvokeForeground(Syscall::OPEN, rom, kReadOnly, 0) != 3 ||
        InvokeForeground(Syscall::READ, 3, address, 1) != -kFault ||
        InvokeForeground(Syscall::READ, 3, buffer, 8) != 8 || bytes[0] != 'r' || bytes[7] != 'y' ||
        InvokeForeground(Syscall::DUP2, 3, 1023, 0) != 1023 ||
        InvokeForeground(Syscall::CLOSE, 3, 0, 0) ||
        InvokeForeground(Syscall::READ, 1023, buffer, 2) != 2 || bytes[0] != ' ' ||
        bytes[1] != 's') {
        Exit(10);
    }
    if (InvokeForeground(Syscall::OPEN, path, kReadWrite | kCreate | kExclusive, 0600) != 3 ||
        InvokeForeground(Syscall::WRITE, 3, address, 4) != 4 ||
        InvokeForeground(Syscall::DUP, 3, 0, 0) != 4 ||
        InvokeForeground(Syscall::UNLINK, path, 0, 0) ||
        InvokeForeground(Syscall::OPEN, path, kReadOnly, 0) != -kNoEntry ||
        InvokeForeground(Syscall::LSEEK, 4, 0, 0) != 0 ||
        InvokeForeground(Syscall::READ, 3, buffer, 16) != 4 || bytes[0] != 'f' || bytes[3] != 'e' ||
        InvokeForeground(Syscall::READ, 4, buffer, 1) != 0) {
        Exit(11);
    }
    PollEntry entries[] = {
        {  -1,  kPollRead, 99},
        {   1, kPollWrite,  0},
        {1023,  kPollRead,  0},
        { 777,          0,  0}
    };
    if (InvokeForeground(Syscall::POLL, reinterpret_cast<uintptr_t>(entries), 4, 0) != 3 ||
        entries[0].result_ || entries[1].result_ != kPollWrite || entries[2].result_ != kPollRead ||
        entries[3].result_ != kPollInvalid ||
        InvokeForeground(Syscall::POLL, top - 1, 1, 0) != -kFault) {
        Exit(12);
    }

    /*
     * Leave the unlinked file and high ROM alias open for exit cleanup.
     */
    g_zero    = 99;
    g_initial = 17;
    Exit(
        InvokeForeground(Syscall::WRITE, 2, address, sizeof(report) - 1) == sizeof(report) - 1 ? 0
                                                                                               : 8);
#elif defined(MINIOS_PROBE_PRIVILEGED)
    asm volatile("csrw satp, zero" ::: "memory");
    Exit(6);
#elif defined(MINIOS_PROBE_FAULT)
    const uint8_t byte = *reinterpret_cast<const volatile uint8_t*>(MINIOS_PROBE_KERNEL);
    Exit(byte == 0 ? 1 : 2);
#elif defined(MINIOS_PROBE_CODE)
    const uintptr_t entry = reinterpret_cast<uintptr_t>(_start) & ~uintptr_t{1};
    *reinterpret_cast<volatile uint8_t*>(entry) = 0;
    Exit(3);
#elif defined(MINIOS_PROBE_GUARD)
    using namespace XOS::MiniOS::Detail;
    constexpr uintptr_t guard =
        kForegroundBase + (kForegroundStackFirstPage - 1) * kForegroundPageBytes;
    *reinterpret_cast<volatile uint8_t*>(guard) = 0;
    Exit(4);
#elif defined(MINIOS_PROBE_NOEXEC)
    uintptr_t address = reinterpret_cast<uintptr_t>(&g_instruction);
#if defined(__thumb__)
    address |= 1;
#endif

    /*
     * Keep the indirect call and the original data address visible in the machine code.
     */
    asm volatile("" : "+r"(address));
    reinterpret_cast<void (*)()>(address)();
    Exit(5);
#elif defined(MINIOS_PROBE_WAIT)
    static constexpr char waiting[] = "waiting\n";
    static constexpr char reading[] = "reading\n";
    char                  byte      = 0;
    const auto            buffer    = reinterpret_cast<uintptr_t>(&byte);
    PollEntry             input[]   = {
        {0, kPollRead, 99},
        {7, kPollRead, 99}
    };
    const auto entries = reinterpret_cast<uintptr_t>(input);
    if (InvokeForeground(Syscall::DUP2, 0, 7, 0) != 7 || InvokeForeground(Syscall::READ, 0, 0, 0) ||
        InvokeForeground(Syscall::READ, 7, 1, 1) != -kFault ||
        InvokeForeground(Syscall::POLL, entries, 2, 12) || input[0].result_ || input[1].result_ ||
        InvokeForeground(Syscall::POLL, 0, 0, 65)) {
        Exit(13);
    }
    InvokeForeground(Syscall::WRITE, 1, reinterpret_cast<uintptr_t>(waiting), sizeof(waiting) - 1);
    if (InvokeForeground(Syscall::POLL, entries, 2, 1500) != 2 || input[0].result_ != kPollRead ||
        input[1].result_ != kPollRead || InvokeForeground(Syscall::POLL, entries, 2, 0) != 2 ||
        InvokeForeground(Syscall::READ, 7, buffer, 1) != 1 || byte != 'A' ||
        InvokeForeground(Syscall::POLL, entries, 2, 0)) {
        Exit(14);
    }
    InvokeForeground(Syscall::WRITE, 1, reinterpret_cast<uintptr_t>(reading), sizeof(reading) - 1);
    if (InvokeForeground(Syscall::READ, 0, buffer, 1) != 1 || byte != 'B') {
        Exit(15);
    }
    const auto pid = InvokeForeground(Syscall::FORK, 0, 0, 0);
    if (!pid) {
        if (InvokeForeground(Syscall::READ, 0, buffer, 1) != 1 || byte != 'C' ||
            InvokeForeground(Syscall::POLL, 0, 0, 3)) {
            Exit(17);
        }
        Exit(18);
    }
    InvokeForeground(Syscall::YIELD, 0, 0, 0);
    static constexpr char parked[] = "child parked\n";
    InvokeForeground(Syscall::WRITE, 1, reinterpret_cast<uintptr_t>(parked), sizeof(parked) - 1);
    int status = 0;
    if (pid <= 0 ||
        InvokeForeground(Syscall::WAITPID, pid, reinterpret_cast<uintptr_t>(&status), 0) != pid ||
        status != (18 << 8) || byte != 'B') {
        Exit(19);
    }

    /*
     * The watchdog must resume after the UART wait.
     */
    for (;;) {
        asm volatile("" ::: "memory");
    }
#elif defined(MINIOS_PROBE_PARALLEL) || defined(MINIOS_PROBE_COMPUTE)
    unsigned   ids[6]{};
    const auto count = InvokeForeground(Syscall::CPU_COUNT, 1, 0, 0);
    if (count < 1 || count > 8 || XOS::MiniOS::User::ForegroundCpu()) {
        Exit(72);
    }
    __atomic_store_n(&g_seen, 1u, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < 6; ++i) {
        if (InvokeForeground(
                Syscall::CREATE_THREAD,
                reinterpret_cast<uintptr_t>(&ids[i]),
                reinterpret_cast<uintptr_t>(Compute),
                i)) {
            Exit(80 + i);
        }
    }
    for (unsigned i = 0; i < 6; ++i) {
        uintptr_t result = 0;
        if (InvokeForeground(
                Syscall::JOIN_THREAD, ids[i], reinterpret_cast<uintptr_t>(&result), 0) ||
            result != Expected(i, kIterations)) {
            Exit(74);
        }
    }
    if (__atomic_load_n(&g_done, __ATOMIC_ACQUIRE) != 6) {
        Exit(75);
    }
    const unsigned seen = __atomic_load_n(&g_seen, __ATOMIC_RELAXED);
    if (seen != (1u << count) - 1) {
        constexpr char kDigits[] = "0123456789abcdef";
        const char     mask[]    = {
            'c', 'p', 'u', ' ', kDigits[(seen >> 4) & 15], kDigits[seen & 15], '\n'};
        InvokeForeground(Syscall::WRITE, 1, reinterpret_cast<uintptr_t>(mask), sizeof(mask));
        Exit(75);
    }
    const char report[] = {static_cast<char>('0' + count), '\n'};
    InvokeForeground(Syscall::WRITE, 1, reinterpret_cast<uintptr_t>(report), sizeof(report));
    Exit(0);
#elif defined(MINIOS_PROBE_MIGRATE)
    unsigned  id;
    uintptr_t value = 0;
    if (InvokeForeground(
            Syscall::CREATE_THREAD,
            reinterpret_cast<uintptr_t>(&id),
            reinterpret_cast<uintptr_t>(Migrate),
            0x71c5)) {
        Exit(77);
    }

    /*
     * An immediate join would leave only one runnable thread on the boot
     * CPU. Keep both threads runnable until a secondary has been observed.
     */
    while (!__atomic_load_n(&g_observedWorker, __ATOMIC_ACQUIRE)) {
        asm volatile("" ::: "memory");
    }
    if (InvokeForeground(Syscall::JOIN_THREAD, id, reinterpret_cast<uintptr_t>(&value), 0) ||
        value != 0x71c5) {
        Exit(77);
    }
    Exit(0);
#elif defined(MINIOS_PROBE_REMOTE)
    unsigned id;
    if (InvokeForeground(
            Syscall::CREATE_THREAD,
            reinterpret_cast<uintptr_t>(&id),
            reinterpret_cast<uintptr_t>(Fault),
            0)) {
        Exit(76);
    }
    for (;;) {
        asm volatile("" ::: "memory");
    }
#elif defined(MINIOS_PROBE_THREADS)
    if (!XOS::MiniOS::Benchmark::PrepareReplacement()) {
        Exit(50);
    }
    errno = 99;
    unsigned   ids[16]{};
    const auto address = reinterpret_cast<uintptr_t>(ids);
    const auto entry   = reinterpret_cast<uintptr_t>(Worker);
    if (InvokeForeground(Syscall::JOIN_THREAD, 1, 0, 0) != -kDeadlock ||
        InvokeForeground(Syscall::CREATE_THREAD, 0, entry, 0) != -kFault ||
        InvokeForeground(Syscall::CREATE_THREAD, address, address, 0) != -kFault) {
        Exit(41);
    }
    unsigned count = 0;
    while (count < 16) {
        const auto value = InvokeForeground(
            Syscall::CREATE_THREAD, reinterpret_cast<uintptr_t>(&ids[count]), entry, count);
        if (value == -kAgain) {
            break;
        }
        if (value || ids[count] != count + 2) {
            Exit(42);
        }
        ++count;
    }
    if (count < 3 || count == 16) {
        Exit(43);
    }
    for (auto& started : g_started) {
        while (!__atomic_load_n(&started, __ATOMIC_ACQUIRE)) {
            asm volatile("" ::: "memory");
        }
    }
    if (chdir("/bin")) {
        Exit(49);
    }
    __atomic_store_n(&g_release, 1u, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < count; ++i) {
        uintptr_t result = 0;
        if (InvokeForeground(Syscall::JOIN_THREAD, ids[i], 1, 0) != -kFault ||
            InvokeForeground(
                Syscall::JOIN_THREAD, ids[i], reinterpret_cast<uintptr_t>(&result), 0) ||
            result != 91 + i ||
            InvokeForeground(Syscall::JOIN_THREAD, ids[i], 0, 0) != -kNoThread) {
            Exit(44);
        }
    }
    if (InvokeForeground(Syscall::CREATE_THREAD, address, entry, 3) ||
        InvokeForeground(Syscall::JOIN_THREAD, ids[0], 0, 0)) {
        Exit(45);
    }
    Exit(
        errno == 99 && !chdir("..") && XOS::MiniOS::Benchmark::AtDirectory("/") &&
                XOS::MiniOS::Benchmark::FinishReplacement()
            ? 0
            : 47);
#elif defined(MINIOS_PROBE_FORK)
    static volatile unsigned data   = 27;
    volatile unsigned        local  = 35;
    const auto               path   = reinterpret_cast<uintptr_t>("/bin/shared-data");
    const auto               fd     = InvokeForeground(Syscall::OPEN, path, kReadOnly, 0);
    int                      status = 0;
    const auto               output = reinterpret_cast<uintptr_t>(&status);
    char                     byte   = 0;
    const auto               buffer = reinterpret_cast<uintptr_t>(&byte);
    if (fd != 3 || InvokeForeground(Syscall::GETPID, 0, 0, 0) != 1) {
        Exit(50);
    }
    const auto child = InvokeForeground(Syscall::FORK, 0, 0, 0);
    if (!child) {
        if (data != 27 || local != 35 || InvokeForeground(Syscall::GETPID, 0, 0, 0) != 2 ||
            InvokeForeground(Syscall::READ, fd, buffer, 1) != 1 || byte != 'r' ||
            InvokeForeground(Syscall::CLOSE, fd, 0, 0)) {
            Exit(51);
        }
        data  = 55;
        local = 42;
        InvokeForeground(Syscall::YIELD, 0, 0, 0);
        Exit(data == 55 && local == 42 ? 7 : 52);
    }
    if (child != 2 || InvokeForeground(Syscall::WAITPID, child, output, 0) != child ||
        status != (7 << 8) || data != 27 || local != 35 || byte != 0 ||
        InvokeForeground(Syscall::READ, fd, buffer, 1) != 1 || byte != 'e') {
        Exit(53);
    }
    if (!XOS::MiniOS::Benchmark::DescriptorInheritance()) {
        Exit(79);
    }
    const auto fault = InvokeForeground(Syscall::FORK, 0, 0, 0);
    if (!fault) {
        *reinterpret_cast<volatile uint8_t*>(XOS::MiniOS::Detail::kForegroundBase) = 0;
        Exit(54);
    }
    if (fault < 0 || InvokeForeground(Syscall::WAITPID, UINTPTR_MAX, output, 0) != fault ||
        status != 11 || InvokeForeground(Syscall::WAITPID, fault, 0, 0) != -kNoChild) {
        Exit(55);
    }
    unsigned count = 0;
    while (count < 16) {
        const auto pid = InvokeForeground(Syscall::FORK, 0, 0, 0);
        if (!pid) {
            data = static_cast<unsigned>(InvokeForeground(Syscall::GETPID, 0, 0, 0));
            InvokeForeground(Syscall::YIELD, 0, 0, 0);
            Exit(data);
        }
        if (pid == -kNoMemory) {
            break;
        }
        if (pid < 0) {
            Exit(56);
        }
        ++count;
    }
    if (count < 2 || count == 16) {
        Exit(57);
    }
    while (count--) {
        const auto pid = InvokeForeground(Syscall::WAITPID, UINTPTR_MAX, output, 0);
        if (pid <= 0 || status != pid * 256 || data != 27) {
            Exit(58);
        }
    }
    const auto last = InvokeForeground(Syscall::FORK, 0, 0, 0);
    if (!last) {
        Exit(9);
    }
    int        childStatus = 0;
    const auto slot        = reinterpret_cast<uintptr_t>(&childStatus);
    auto       waited      = InvokeForeground(Syscall::WAITPID, last, slot, kWaitNoHang);
    if (!waited) {
        waited = InvokeForeground(Syscall::WAITPID, last, slot, 0);
    }
    Exit(last > 0 && waited == last && childStatus == (9 << 8) ? 0 : 59);
#elif defined(MINIOS_PROBE_SPIN)
    for (;;) {
        asm volatile("" ::: "memory");
    }
#endif
}

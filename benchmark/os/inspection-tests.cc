/**
 * @file inspection-tests.cc
 * @brief Exercises live port ownership, process resources and forced child termination.
 */

#include <os/os.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {
namespace Os = XOS::OS;

#ifdef _WIN32
using Socket                  = SOCKET;
constexpr auto kInvalidSocket = INVALID_SOCKET;
#else
using Socket                  = int;
constexpr auto kInvalidSocket = -1;
#endif

/**
 * @brief Report a failed check independently of the build type's assert settings.
 * @param passed True if the assertion holds.
 * @param description Description printed before stopping on failure.
 */
void Check(bool passed, std::string_view description) {
    if (!passed) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

/**
 * @brief Close an owned test socket.
 * @param socket Native socket.
 */
void CloseSocket(Socket socket) {
#ifdef _WIN32
    closesocket(socket);
#else
    close(socket);
#endif
}

/**
 * @brief Verify occupancy and ownership using a real loopback socket.
 * @param protocol Transport to test.
 * @param family IPv4 or IPv6 address family.
 * @param requireBoundOwner Whether the test environment is expected to expose bound-only TCP
 * owners.
 */
void CheckPort(Os::PortProtocol protocol, int family, bool requireBoundOwner = false) {
    const auto tcp    = protocol == Os::PortProtocol::TCP;
    const auto socket = ::socket(family, tcp ? SOCK_STREAM : SOCK_DGRAM, 0);
    if (socket == kInvalidSocket && family == AF_INET6) {
        return;
    }
    Check(socket != kInvalidSocket, "Create inspection test socket");

    sockaddr_in  local4{};
    sockaddr_in6 local6{};
    local4.sin_family      = AF_INET;
    local4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local6.sin6_family     = AF_INET6;
    local6.sin6_addr       = in6addr_loopback;
    auto* address          = family == AF_INET ? reinterpret_cast<sockaddr*>(&local4)
                                               : reinterpret_cast<sockaddr*>(&local6);
#ifdef _WIN32
    int length = family == AF_INET ? sizeof(local4) : sizeof(local6);
#else
    socklen_t length = family == AF_INET ? sizeof(local4) : sizeof(local6);
#endif
    if (::bind(socket, address, length) != 0 && family == AF_INET6) {
        CloseSocket(socket);
        return;
    }
    Check(getsockname(socket, address, &length) == 0, "Read assigned test port");
    const auto port = ntohs(family == AF_INET ? local4.sin_port : local6.sin6_port);
    Check(port != 0, "Assign a nonzero port");
    const auto bound = Os::IsPortOccupied(port, protocol);
    Check(bound && bound.GetValue(), "Recognize a bound socket before listening");
    const auto pid = Os::GetPid();
    Check(static_cast<bool>(pid), "Identify the current process");
    if (tcp) {
        if (requireBoundOwner) {
            const auto usage = Os::GetPortUsage(port, protocol);
            Check(
                usage && usage.GetValue().occupied_ &&
                    std::ranges::binary_search(usage.GetValue().process_ids_, pid.GetValue()),
                "Attribute a bound TCP socket before listen");
        }
        Check(listen(socket, 1) == 0, "Listen on port for inspection");
    }
    const auto status = Os::GetPortUsage(port, protocol);
    if (!status) {
        std::cerr << status.GetError().message() << '\n';
    }
    Check(status && status.GetValue().occupied_, "Recognize an occupied TCP or UDP port");
    if (Os::Supports("get_port_owners")) {
        Check(
            std::ranges::find(status.GetValue().process_ids_, pid.GetValue()) !=
                status.GetValue().process_ids_.end(),
            family == AF_INET ? "Attribute the IPv4 endpoint to this process"
                              : "Attribute the IPv6 endpoint to this process");
    }
    CloseSocket(socket);
    const auto released = Os::IsPortOccupied(port, protocol);
    Check(released && !released.GetValue(), "Recognize an available port after close");
}

/**
 * @brief Bind a fresh local UDP port for a test without creating a network peer.
 * @return The owned socket and its allocated port in host byte order.
 */
std::pair<Socket, int> BindTestUdp() {
    const auto socket = ::socket(AF_INET, SOCK_DGRAM, 0);
    Check(socket != kInvalidSocket, "Create a loopback UDP socket");
    sockaddr_in address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#ifdef _WIN32
    int length = sizeof(address);
#else
    socklen_t length = sizeof(address);
#endif
    auto* native = reinterpret_cast<sockaddr*>(&address);
    Check(
        bind(socket, native, length) == 0 && getsockname(socket, native, &length) == 0,
        "Allocate a loopback UDP port");
    return {socket, ntohs(address.sin_port)};
}

/**
 * @brief Run simultaneous snapshots and occupancy probes against the same released test port.
 */
void CheckConcurrentProbes() {
    const auto [socket, port] = BindTestUdp();
    CloseSocket(socket);
    constexpr auto                    kWorkers = 8;
    std::barrier                      ready(kWorkers);
    std::array<std::thread, kWorkers> workers;
    std::atomic<bool>                 correct = true;
    for (int index = 0; index < kWorkers; ++index) {
        workers[index] = std::thread([&, index] {
            ready.arrive_and_wait();
            for (int attempt = 0; attempt < 64; ++attempt) {
                if (index % 2 == 0) {
                    const auto occupied = Os::IsPortOccupied(port, Os::PortProtocol::UDP);
                    if (!occupied || occupied.GetValue()) {
                        correct = false;
                    }
                } else {
                    const auto usage = Os::GetPortUsage(port, Os::PortProtocol::UDP);
                    if (!usage || usage.GetValue().occupied_ ||
                        !usage.GetValue().process_ids_.empty()) {
                        correct = false;
                    }
                }
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    Check(correct, "Concurrent local queries agree that the released UDP port is free");
}

#ifndef _WIN32
/**
 * @brief Verify both PIDs sharing a UDP socket and removal after the child exits.
 */
void CheckSharedOwners() {
    const auto [socket, port] = BindTestUdp();
    const auto child          = fork();
    Check(child >= 0, "Fork a disposable shared socket owner");
    if (!child) {
        for (;;) {
            pause();
        }
    }
    const auto shared    = Os::GetPortUsage(port, Os::PortProtocol::UDP);
    const auto signaled  = kill(child, SIGKILL);
    int        status    = 0;
    const auto waited    = waitpid(child, &status, 0);
    const auto remaining = Os::GetPortUsage(port, Os::PortProtocol::UDP);
    const auto exited    = Os::GetProcessInfo(child);
    CloseSocket(socket);
    Check(signaled == 0 && waited == child, "Reap the disposable socket owner");
    Check(
        shared && shared.GetValue().occupied_ &&
            std::ranges::binary_search(shared.GetValue().process_ids_, getpid()) &&
            std::ranges::binary_search(shared.GetValue().process_ids_, child),
        "Report both processes sharing the same socket");
    Check(
        remaining && remaining.GetValue().occupied_ &&
            std::ranges::binary_search(remaining.GetValue().process_ids_, getpid()) &&
            !std::ranges::binary_search(remaining.GetValue().process_ids_, child),
        "Remove the exited child from a fresh port snapshot");
    Check(
        !exited && exited.GetError() == std::errc::no_such_process,
        "Report that the reaped process no longer exists");
}
#endif

#if defined(__linux__) && defined(SO_REUSEPORT)
/**
 * @brief Verify a listener and a bound-only TCP socket can both be attributed on the same port.
 */
void CheckMixedTcpOwners() {
    const auto listener = ::socket(AF_INET, SOCK_STREAM, 0);
    const auto standby  = ::socket(AF_INET, SOCK_STREAM, 0);
    const int  reuse    = 1;
    Check(
        listener != kInvalidSocket && standby != kInvalidSocket &&
            setsockopt(listener, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse)) == 0 &&
            setsockopt(standby, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse)) == 0,
        "Create TCP sockets that can share a port");
    sockaddr_in address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size          = sizeof(address);
    auto*     local         = reinterpret_cast<sockaddr*>(&address);
    Check(
        bind(listener, local, size) == 0 && getsockname(listener, local, &size) == 0 &&
            listen(listener, 1) == 0 && bind(standby, local, size) == 0,
        "Bind the TCP listener and standby to the same port");

    int readyPipe[2];
    Check(pipe(readyPipe) == 0, "Create socket ownership synchronization pipe");
    const auto child = fork();
    Check(child >= 0, "Fork the disposable bound-only TCP owner");
    if (child == 0) {
        close(readyPipe[0]);
        close(listener);
        if (write(readyPipe[1], "x", 1) != 1) {
            _exit(2);
        }
        close(readyPipe[1]);
        for (;;) {
            pause();
        }
    }
    close(readyPipe[1]);
    close(standby);
    char       marker;
    const auto ready = read(readyPipe[0], &marker, 1);
    close(readyPipe[0]);
    const auto usage    = Os::GetPortUsage(ntohs(address.sin_port));
    const auto signaled = kill(child, SIGKILL);
    int        status   = 0;
    const auto waited   = waitpid(child, &status, 0);
    close(listener);
    Check(ready == 1 && signaled == 0 && waited == child, "Reap the bound-only TCP owner");
    Check(
        usage && std::ranges::binary_search(usage.GetValue().process_ids_, getpid()) &&
            std::ranges::binary_search(usage.GetValue().process_ids_, child),
        "Attribute listening and bound-only sockets at the same TCP port");
}
#endif

/**
 * @brief Verify process inventory and resources for the calling test process.
 */
void CheckInventory() {
    const auto pid = Os::GetPid();
    Check(static_cast<bool>(pid), "Read the current PID");
    const auto processes = Os::ListProcesses();
    const auto info      = Os::GetProcessInfo(pid.GetValue());
    Check(
        info && info.GetValue().pid_ == pid.GetValue() && info.GetValue().user_cpu_time_ &&
            info.GetValue().system_cpu_time_,
        "Read current process identity and CPU time");
    if (Os::Supports("os.getppid")) {
        const auto parent = Os::GetPpid();
        Check(
            parent && info.GetValue().parent_pid_ == parent.GetValue(),
            "Parent PID agrees with the current process snapshot");
    }
    if (Os::Supports("list_processes")) {
        Check(
            processes && std::ranges::is_sorted(processes.GetValue(), {}, &Os::ProcessInfo::pid_),
            "Return a sorted process snapshot");
        Check(
            std::ranges::find(processes.GetValue(), pid.GetValue(), &Os::ProcessInfo::pid_) !=
                processes.GetValue().end(),
            "Enumerate the current process");
        Check(
            info.GetValue().name_ && !info.GetValue().name_->empty() &&
                info.GetValue().resident_memory_bytes_.has_value() &&
                info.GetValue().virtual_memory_bytes_.value_or(0) > 0 &&
                *info.GetValue().virtual_memory_bytes_ >= *info.GetValue().resident_memory_bytes_,
            "Read the process name, resident memory and virtual address space");
    } else {
        Check(!processes && Os::IsUnsupported(processes.GetError()), "Unsupported enumeration");
    }
}

/**
 * @brief Start a dedicated child, terminate it by positive PID and verify its exit.
 */
void CheckTermination() {
#ifdef _WIN32
    std::array<wchar_t, 32768> path{};
    Check(GetModuleFileNameW(nullptr, path.data(), path.size()) != 0, "Locate child executable");
    std::wstring command = L"\"" + std::wstring(path.data()) + L"\" --test-child";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    Check(
        CreateProcessW(
            path.data(),
            command.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            nullptr,
            &startup,
            &child) != 0,
        "Start disposable Windows child process");
    CloseHandle(child.hThread);
    const auto query  = Os::GetProcessInfo(child.dwProcessId);
    const auto parent = Os::GetParentProcessInfo(child.dwProcessId);
    const auto result = Os::ForceTerminateProcess(child.dwProcessId);
    if (!result) {
        TerminateProcess(child.hProcess, 1);
    }
    const auto waited = WaitForSingleObject(child.hProcess, 5000);
    CloseHandle(child.hProcess);
    Check(query && query.GetValue().pid_ == child.dwProcessId, "Inspect a distinct Windows PID");
    Check(
        parent && parent.GetValue().pid_ == GetCurrentProcessId() &&
            query.GetValue().parent_pid_ == parent.GetValue().pid_,
        "Resolve the Windows child's parent and its details");
    Check(result && waited == WAIT_OBJECT_0, "Forcibly terminate the Windows child");
#else
    const auto child = fork();
    Check(child >= 0, "Fork a disposable child process");
    if (child == 0) {
        for (;;) {
            pause();
        }
    }
    const auto query  = Os::GetProcessInfo(child);
    const auto parent = Os::GetParentProcessInfo(child);
    const auto result = Os::ForceTerminateProcess(child);
    if (!result) {
        kill(child, SIGKILL);
    }
    int        status = 0;
    const auto waited = waitpid(child, &status, 0);
    if (Os::Supports("list_processes")) {
        Check(query && query.GetValue().pid_ == child, "Inspect a distinct POSIX PID");
        Check(
            parent && parent.GetValue().pid_ == getpid() &&
                query.GetValue().parent_pid_ == parent.GetValue().pid_,
            "Resolve the POSIX child's parent and its details");
    }
    Check(
        result && waited == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL,
        "Forcibly terminate the POSIX child");
#endif
}

}  // namespace

#ifdef __linux__
/**
 * @brief Check safe degradation inside a guest with missing or foreign procfs.
 */
void CheckIsolatedPidView() {
    namespace Os   = XOS::OS;
    const auto pid = Os::GetPid();
    Check(static_cast<bool>(pid), "Read the PID without procfs");
    const auto self = Os::GetProcessInfo(pid.GetValue());
    Check(
        self && self.GetValue().pid_ == pid.GetValue() && self.GetValue().user_cpu_time_ &&
            self.GetValue().system_cpu_time_ && self.GetValue().peak_resident_memory_bytes_,
        "Keep self CPU and memory counters without a matching procfs");
    const auto processes = Os::ListProcesses();
    const auto parent    = Os::GetParentProcessInfo(pid.GetValue());
    Check(
        !processes && Os::IsUnsupported(processes.GetError()) && !parent &&
            Os::IsUnsupported(parent.GetError()),
        "Reject process enumeration and ancestry from a missing or foreign PID view");

    const auto descriptor = socket(AF_INET, SOCK_DGRAM, 0);
    Check(descriptor >= 0, "Create an isolated UDP socket");
    sockaddr_in address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size          = sizeof(address);
    Check(
        bind(descriptor, reinterpret_cast<sockaddr*>(&address), size) == 0 &&
            getsockname(descriptor, reinterpret_cast<sockaddr*>(&address), &size) == 0,
        "Bind an isolated UDP port");
    const auto usage = Os::GetPortUsage(ntohs(address.sin_port), Os::PortProtocol::UDP);
    close(descriptor);
    Check(
        usage && usage.GetValue().occupied_ && usage.GetValue().process_ids_.empty() &&
            !usage.GetValue().owners_complete_,
        "Keep port occupancy without returning PIDs from another namespace");
}
#endif

/**
 * @brief Run live inspection regressions or act as a disposable child.
 * @param argc Number of command-line arguments.
 * @param argv Command-line arguments.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
#ifdef __linux__
    if (argc > 1 && std::string_view(argv[1]) == "--require-isolated-pid-view") {
        CheckIsolatedPidView();
        std::cout << "XOS OS isolated PID view passed\n";
        return 0;
    }
#endif
    if (argc > 1 && std::string_view(argv[1]) == "--test-child") {
        std::this_thread::sleep_for(std::chrono::seconds(20));
        return 0;
    }
    const bool requireBoundOwner =
        argc > 1 && std::string_view(argv[1]) == "--require-bound-tcp-owner";
    const auto invalidPid      = Os::ForceTerminateProcess(0);
    const auto invalidNegative = Os::ForceTerminateProcess(-1);
    const auto invalidPort     = Os::GetPortUsage(65536);
    Check(
        !invalidPid && invalidPid.GetError() == std::errc::invalid_argument && !invalidNegative &&
            invalidNegative.GetError() == std::errc::invalid_argument && !invalidPort &&
            invalidPort.GetError() == std::errc::invalid_argument,
        "Reject invalid IDs and ports before dispatch");
    if (Os::Supports("get_process_info")) {
        CheckInventory();
        CheckTermination();
    } else {
        const auto info      = Os::GetProcessInfo(1);
        const auto processes = Os::ListProcesses();
        Check(
            !info && Os::IsUnsupported(info.GetError()) && !processes &&
                Os::IsUnsupported(processes.GetError()),
            "Unsupported process inspection");
    }
    if (Os::Supports("get_port_usage")) {
#ifdef _WIN32
        WSADATA data{};
        Check(WSAStartup(MAKEWORD(2, 2), &data) == 0, "Initialize Windows test sockets");
#endif
        CheckPort(Os::PortProtocol::TCP, AF_INET, requireBoundOwner);
        CheckPort(Os::PortProtocol::UDP, AF_INET);
        CheckPort(Os::PortProtocol::TCP, AF_INET6, requireBoundOwner);
        CheckPort(Os::PortProtocol::UDP, AF_INET6);
        CheckConcurrentProbes();
#ifdef _WIN32
        WSACleanup();
#else
        if (Os::Supports("get_port_owners")) {
            CheckSharedOwners();
        }
#if defined(__linux__) && defined(SO_REUSEPORT)
        if (requireBoundOwner) {
            CheckMixedTcpOwners();
        }
#endif
#endif
    } else {
        const auto port = Os::GetPortUsage(8080);
        Check(!port && Os::IsUnsupported(port.GetError()), "Unsupported local port lookup");
    }
    std::cout << "XOS OS inspection tests passed (" << Os::GetBackend() << ")\n";
    return 0;
}

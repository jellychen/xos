/**
 * @file iocp.cc
 * @brief Implements service sockets through overlapped Winsock and an I/O completion port.
 */

#include "socket-state.h"
#include "../backend.h"

#include <atomic>
#include <unordered_map>
#include <utility>

#include <windows.h>
#include <mstcpip.h>
#include <ws2tcpip.h>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Interpret a Winsock overlapped submission.
 * @param started True when Winsock reported synchronous success.
 * @return Empty when exactly one packet is expected, or the native submission error.
 */
std::error_code CheckSubmission(bool started) noexcept {
    if (started) {
        return {};
    }
    const int error = WSAGetLastError();
    return error == WSA_IO_PENDING ? std::error_code{}
                                   : std::error_code(error, std::system_category());
}

/**
 * @brief Normalize bind conflicts and missing Winsock capabilities.
 * @return Portable capability or bind error, otherwise the native socket error.
 */
std::error_code BindError() noexcept {
    const int error = WSAGetLastError();
    if (error == WSAEADDRINUSE) {
        return std::make_error_code(std::errc::address_in_use);
    }
    if (error == WSAEACCES) {
        return std::make_error_code(std::errc::permission_denied);
    }
    if (error == WSAEAFNOSUPPORT || error == WSAEPROTONOSUPPORT || error == WSAEOPNOTSUPP ||
        error == WSAESOCKTNOSUPPORT || error == WSAENOPROTOOPT) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return {error, std::system_category()};
}

/**
 * @brief Drives overlapped accept, receive, and send operations on a single completion port.
 */
class IocpBackend final : public Backend {
public:

    /**
     * @brief Initialize Winsock and open an IOCP with concurrency one.
     * @throws std::system_error If Winsock or the completion port cannot initialize.
     */
    IocpBackend() {
        WSADATA version{};
        if (const int error = WSAStartup(MAKEWORD(2, 2), &version)) {
            throw std::system_error(error, std::system_category(), "WSAStartup");
        }
        port_ = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
        if (port_ == nullptr) {
            const auto error = GetLastError();
            WSACleanup();
            throw std::system_error(
                static_cast<int>(error), std::system_category(), "CreateIoCompletionPort");
        }
    }

    /**
     * @brief Cancel sockets, drain all owed packets, and release the completion port.
     */
    ~IocpBackend() override {
        for (auto& [id, state] : sockets_) {
            Cancel(*state);
        }
        while (pending_ != 0) {
            DWORD       bytes;
            ULONG_PTR   id;
            OVERLAPPED* request = nullptr;
            GetQueuedCompletionStatus(port_, &bytes, &id, &request, INFINITE);
            if (request != nullptr) {
                --pending_;
            }
        }
        sockets_.clear();
        CloseHandle(port_);
        WSACleanup();
    }

    /**
     * @brief Bind an IPv4 or IPv6 listener and register it with the completion port.
     * @param endpoint Numeric local address and port.
     * @param datagram True for UDP.
     * @param id Output socket generation.
     * @param port Output bound port.
     * @return Empty on success or the native bind error.
     */
    std::error_code Bind(
        const Endpoint& endpoint,
        bool            datagram,
        std::uintptr_t& id,
        std::uint16_t&  port) override {
        sockaddr_in  v4{};
        sockaddr_in6 v6{};
        const auto   text = std::string(endpoint.address_);
        v4.sin_family     = AF_INET;
        v4.sin_port       = htons(endpoint.port_);
        v6.sin6_family    = AF_INET6;
        v6.sin6_port      = v4.sin_port;
        const bool ipv4   = InetPtonA(AF_INET, text.c_str(), &v4.sin_addr) == 1;
        if (!ipv4 && InetPtonA(AF_INET6, text.c_str(), &v6.sin6_addr) != 1) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        auto* address  = ipv4 ? reinterpret_cast<sockaddr*>(&v4) : reinterpret_cast<sockaddr*>(&v6);
        int   size     = static_cast<int>(ipv4 ? sizeof(v4) : sizeof(v6));
        auto  state    = std::make_unique<SocketState>();
        state->family_ = address->sa_family;
        state->datagram_ = datagram;
        state->fd_       = WSASocketW(
            state->family_,
            datagram ? SOCK_DGRAM : SOCK_STREAM,
            datagram ? IPPROTO_UDP : IPPROTO_TCP,
            nullptr,
            0,
            WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        const DWORD enabled = 1;
        const auto* option  = reinterpret_cast<const char*>(&enabled);
        if (state->fd_ == INVALID_SOCKET ||
            setsockopt(state->fd_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, option, sizeof(enabled)) != 0 ||
            (!ipv4 &&
             setsockopt(state->fd_, IPPROTO_IPV6, IPV6_V6ONLY, option, sizeof(enabled)) != 0) ||
            bind(state->fd_, address, size) != 0 ||
            (!datagram && listen(state->fd_, SOMAXCONN) != 0) ||
            getsockname(state->fd_, address, &size) != 0) {
            return BindError();
        }
        if (!datagram) {
            GUID  extension = WSAID_ACCEPTEX;
            DWORD bytes     = 0;
            if (WSAIoctl(
                    state->fd_,
                    SIO_GET_EXTENSION_FUNCTION_POINTER,
                    &extension,
                    sizeof(extension),
                    &state->accept_,
                    sizeof(state->accept_),
                    &bytes,
                    nullptr,
                    nullptr) != 0) {
                return {WSAGetLastError(), std::system_category()};
            }
        }
#ifdef SIO_UDP_CONNRESET
        if (datagram) {
            // ICMP from an earlier reply must not interrupt a later receive on a shared socket.
            BOOL  reset = FALSE;
            DWORD bytes = 0;
            WSAIoctl(
                state->fd_,
                SIO_UDP_CONNRESET,
                &reset,
                sizeof(reset),
                nullptr,
                0,
                &bytes,
                nullptr,
                nullptr);
        }
#endif
        port = ntohs(ipv4 ? v4.sin_port : v6.sin6_port);
        return Attach(std::move(state), id);
    }

    /**
     * @brief Submit AcceptEx, WSARecv, or WSARecvFrom with stable request storage.
     * @param id Live socket generation.
     * @return Empty if a completion packet is expected.
     */
    std::error_code Read(std::uintptr_t id) override {
        const auto found = sockets_.find(id);
        if (found == sockets_.end() || found->second->fd_ == INVALID_SOCKET) {
            return std::make_error_code(std::errc::bad_file_descriptor);
        }
        auto& state = *found->second;
        // The kernel owns the OVERLAPPED and its buffers until Wait retires the packet.
        if (state.reading_) {
            return std::make_error_code(std::errc::operation_in_progress);
        }
        state.read_           = {};
        DWORD           bytes = 0;
        std::error_code error;
        if (state.accept_ != nullptr) {
            state.accepted_ = WSASocketW(
                state.family_,
                SOCK_STREAM,
                IPPROTO_TCP,
                nullptr,
                0,
                WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
            if (state.accepted_ == INVALID_SOCKET) {
                return {WSAGetLastError(), std::system_category()};
            }
            constexpr DWORD kAddressBytes = sizeof(sockaddr_storage) + 16;
            error                         = CheckSubmission(
                state.accept_(
                    state.fd_,
                    state.accepted_,
                    state.addresses_.data(),
                    0,
                    kAddressBytes,
                    kAddressBytes,
                    &bytes,
                    &state.read_) != FALSE);
            if (error) {
                closesocket(std::exchange(state.accepted_, INVALID_SOCKET));
            }
        } else {
            state.input_.resize(state.datagram_ ? 65536 : 16384);
            WSABUF buffer{static_cast<ULONG>(state.input_.size()), state.input_.data()};
            state.flags_     = 0;
            state.peer_size_ = sizeof(state.peer_);
            error            = CheckSubmission(
                state.datagram_
                    ? WSARecvFrom(
                          state.fd_,
                          &buffer,
                          1,
                          nullptr,
                          &state.flags_,
                          reinterpret_cast<sockaddr*>(&state.peer_),
                          &state.peer_size_,
                          &state.read_,
                          nullptr) == 0
                    : WSARecv(
                          state.fd_, &buffer, 1, nullptr, &state.flags_, &state.read_, nullptr) ==
                          0);
        }
        if (!error) {
            state.reading_ = true;
            ++pending_;
        }
        return error;
    }

    /**
     * @brief Transfer outgoing bytes into the socket's stable send buffer.
     * @param id Live socket generation.
     * @param data Owned stream write or UDP reply.
     * @return Empty if a completion packet is expected.
     */
    std::error_code Write(std::uintptr_t id, std::string&& data) override {
        const auto found = sockets_.find(id);
        if (found == sockets_.end() || found->second->fd_ == INVALID_SOCKET) {
            return std::make_error_code(std::errc::bad_file_descriptor);
        }
        auto& state = *found->second;
        if (state.writing_) {
            return std::make_error_code(std::errc::operation_in_progress);
        }
        state.output_ = std::move(data);
        state.sent_   = 0;
        return SubmitWrite(state);
    }

    /**
     * @brief Retire one completion, or continue a partially completed stream write.
     * @param timeoutMs Maximum wait in milliseconds.
     * @param event Receives a completed operation or partial write progress.
     * @return Empty on success or timeout, or a queue failure.
     */
    std::error_code Wait(int timeoutMs, IoEvent& event) override {
        DWORD       bytes   = 0;
        ULONG_PTR   id      = 0;
        OVERLAPPED* request = nullptr;
        const bool  completed =
            GetQueuedCompletionStatus(port_, &bytes, &id, &request, timeoutMs) != FALSE;
        const DWORD status = completed ? ERROR_SUCCESS : GetLastError();
        if (request == nullptr) {
            if (completed) {
                wake_pending_.store(false, std::memory_order_relaxed);
                return {};
            }
            if (status == WAIT_TIMEOUT) {
                return {};
            }
            return {static_cast<int>(status), std::system_category()};
        }
        --pending_;
        const auto found                         = sockets_.find(id);
        auto&      state                         = *found->second;
        const bool read                          = request == &state.read_;
        (read ? state.reading_ : state.writing_) = false;
        if (state.fd_ == INVALID_SOCKET) {
            if (!state.reading_ && !state.writing_) {
                sockets_.erase(found);
            }
            return {};
        }

        event.socket_ = id;
        if (!completed) {
            event.error_ = {static_cast<int>(status), std::system_category()};
        }
        if (!read) {
            event.kind_ = IoEvent::Kind::WRITE;
            state.sent_ += bytes;
            if (completed && state.sent_ < state.output_.size()) {
                event.error_ = !state.datagram_ && bytes != 0
                                   ? SubmitWrite(state)
                                   : std::make_error_code(std::errc::io_error);
                if (!event.error_) {
                    event.kind_ = IoEvent::Kind::WRITE_PROGRESS;
                    return {};
                }
            }
            state.output_ = {};
        } else if (state.accept_ != nullptr) {
            FinishAccept(state, event);
        } else {
            event.kind_ = IoEvent::Kind::READ;
            if (completed) {
                event.data_.assign(state.input_.data(), bytes);
            }
        }
        return {};
    }

    /**
     * @brief Wake the completion port with a packet that has no socket request.
     */
    void Wake() noexcept override {
        if (!wake_pending_.exchange(true, std::memory_order_relaxed) &&
            !PostQueuedCompletionStatus(port_, 0, 0, nullptr)) {
            wake_pending_.store(false, std::memory_order_relaxed);
        }
    }

    /**
     * @brief Close a native socket and retain pending buffers through cancellation.
     * @param id Socket generation, or zero.
     */
    void Close(std::uintptr_t id) noexcept override {
        const auto found = sockets_.find(id);
        if (found == sockets_.end()) {
            return;
        }
        auto& state = *found->second;
        Cancel(state);
        if (!state.reading_ && !state.writing_) {
            sockets_.erase(found);
        }
    }

private:

    /**
     * @brief Cancel operations by closing the socket and any AcceptEx candidate.
     * @param state Socket whose outstanding request buffers remain owned until completion.
     */
    static void Cancel(SocketState& state) noexcept {
        if (state.fd_ != INVALID_SOCKET) {
            closesocket(std::exchange(state.fd_, INVALID_SOCKET));
        }
        if (state.accepted_ != INVALID_SOCKET) {
            closesocket(std::exchange(state.accepted_, INVALID_SOCKET));
        }
    }

    /**
     * @brief Bind a socket's completion key to a newly allocated generation.
     * @param state Transferred socket ownership.
     * @param id Receives the allocated generation.
     * @return Empty on success or the native association error.
     */
    std::error_code Attach(std::unique_ptr<SocketState> state, std::uintptr_t& id) {
        id = ++generation_;
        if (CreateIoCompletionPort(reinterpret_cast<HANDLE>(state->fd_), port_, id, 0) == nullptr) {
            return {static_cast<int>(GetLastError()), std::system_category()};
        }
        sockets_.emplace(id, std::move(state));
        return {};
    }

    /**
     * @brief Finish AcceptEx and associate the new client socket with the completion port.
     * @param listener Socket with a completed accept operation.
     * @param event Receives a new stream identity or an accept error.
     */
    void FinishAccept(SocketState& listener, IoEvent& event) {
        event.kind_ = IoEvent::Kind::ACCEPT;
        auto client = std::make_unique<SocketState>();
        client->fd_ = std::exchange(listener.accepted_, INVALID_SOCKET);
        if (!event.error_) {
            if (setsockopt(
                    client->fd_,
                    SOL_SOCKET,
                    SO_UPDATE_ACCEPT_CONTEXT,
                    reinterpret_cast<const char*>(&listener.fd_),
                    sizeof(listener.fd_)) != 0) {
                event.error_ = {WSAGetLastError(), std::system_category()};
            } else {
                event.error_ = Attach(std::move(client), event.accepted_);
            }
        }
        // A peer may reset during AcceptEx. This does not impair the listener.
        if (event.error_.value() == ERROR_NETNAME_DELETED ||
            event.error_.value() == WSAECONNRESET) {
            event.error_.clear();
            event.accepted_ = 0;
        }
    }

    /**
     * @brief Submit the unsent suffix of a stream write or one UDP datagram.
     * @param state Socket with stable outgoing data.
     * @return Empty if Winsock owes a packet.
     */
    std::error_code SubmitWrite(SocketState& state) {
        state.write_ = {};
        WSABUF buffer{
            static_cast<ULONG>(state.output_.size() - state.sent_),
            state.output_.data() + state.sent_};
        const auto error = CheckSubmission(
            state.datagram_
                ? WSASendTo(
                      state.fd_,
                      &buffer,
                      1,
                      nullptr,
                      0,
                      reinterpret_cast<const sockaddr*>(&state.peer_),
                      state.peer_size_,
                      &state.write_,
                      nullptr) == 0
                : WSASend(state.fd_, &buffer, 1, nullptr, 0, &state.write_, nullptr) == 0);
        if (!error) {
            state.writing_ = true;
            ++pending_;
        }
        return error;
    }

    /**
     * @brief Owned I/O completion port.
     */
    HANDLE port_ = nullptr;
    /**
     * @brief Whether a wake packet has been posted but not yet consumed.
     */
    std::atomic<bool> wake_pending_{false};
    /**
     * @brief Last issued socket identity.
     */
    std::uintptr_t generation_ = 0;
    /**
     * @brief Accepted operations whose packets have not been removed.
     */
    std::size_t pending_ = 0;
    std::unordered_map<std::uintptr_t, std::unique_ptr<SocketState>>
        /**
         * @brief Stable requests.
         */
        sockets_;
};

}  // namespace

/**
 * @brief Construct the Windows IOCP transport.
 * @return Owned overlapped socket backend.
 */
std::unique_ptr<Backend> CreateBackend() {
    return std::make_unique<IocpBackend>();
}

}  // namespace XOS::Service::Detail

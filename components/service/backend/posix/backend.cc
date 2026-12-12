/**
 * @file backend.cc
 * @brief Implements nonblocking POSIX socket operations over a native readiness queue.
 */

#include "../backend.h"
#include "readiness.h"
#include "socket-state.h"

#include "common/functional/scope-exit.h"

#include <array>
#include <cerrno>
#include <unordered_map>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>

namespace XOS::Service::Detail {
namespace {

constexpr std::uintptr_t kWakeId = 1;

/**
 * @brief Set the optional address length on systems with BSD-style socket layouts.
 * @param v4 IPv4 bind address.
 * @param v6 IPv6 bind address.
 */
void SetAddressLengths(auto& v4, auto& v6) noexcept {
    if constexpr (requires { v4.sin_len; }) {
        v4.sin_len = sizeof(v4);
    }
    if constexpr (requires { v6.sin6_len; }) {
        v6.sin6_len = sizeof(v6);
    }
}

/**
 * @brief Select the native queue when available in the current runtime.
 * @return Owned epoll, kqueue or poll queue.
 */
std::unique_ptr<Readiness> CreateReadiness() {
#ifdef XOS_SERVICE_NATIVE_READINESS
    try {
        return CreateNativeReadiness();
    } catch (const std::system_error& error) {
        const auto code = error.code();
        if (code != std::errc::function_not_supported && code != std::errc::operation_not_supported &&
            code != std::errc::operation_not_permitted && code != std::errc::permission_denied) {
            throw;
        }
    }
#endif
    return CreatePollReadiness();
}

/**
 * @brief Configure a new socket or pipe descriptor for the event loop.
 * @param fd Open descriptor.
 * @return Empty on success or a native error.
 */
std::error_code PrepareDescriptor(int fd) noexcept {
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        return {errno, std::generic_category()};
    }
    return {};
}

/**
 * @brief Set descriptor flags and suppress SIGPIPE where it is a socket option.
 * @param fd Open socket descriptor.
 * @return Empty on success or a native error.
 */
std::error_code PrepareSocket(int fd) noexcept {
    if (const auto error = PrepareDescriptor(fd)) {
        return error;
    }
#ifdef SO_NOSIGPIPE
    const int enabled = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) < 0) {
        return {errno, std::generic_category()};
    }
#endif
    return {};
}

/**
 * @brief Maps socket operations to readiness and performs one nonblocking syscall per event.
 */
class PosixBackend final : public Backend {
public:

    /**
     * @brief Register a nonblocking pipe to interrupt a wait from another thread.
     */
    PosixBackend() {
        if (pipe(wake_.data()) < 0) {
            throw std::system_error(errno, std::generic_category(), "service wake pipe");
        }
        Common::ScopeExit rollback([&]() noexcept {
            close(wake_[0]);
            close(wake_[1]);
        });
        for (const int fd : wake_) {
            if (const auto error = PrepareDescriptor(fd)) {
                throw std::system_error(error, "service wake pipe");
            }
        }
        if (const auto error = queue_->Update(kWakeId, wake_[0], 0, 1U)) {
            throw std::system_error(error, "service wake pipe");
        }
        rollback.Release();
    }

    /**
     * @brief Release both ends of the wake pipe.
     */
    ~PosixBackend() override {
        close(wake_[0]);
        close(wake_[1]);
    }

    /**
     * @brief Bind an IPv4 or IPv6 TCP listener or UDP socket.
     * @param endpoint Numeric local address and port.
     * @param datagram True for UDP.
     * @param id Output socket generation.
     * @param port Output bound port.
     * @return Empty on success or the bind error.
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
        const bool ipv4   = inet_pton(AF_INET, text.c_str(), &v4.sin_addr) == 1;
        if (!ipv4 && inet_pton(AF_INET6, text.c_str(), &v6.sin6_addr) != 1) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        SetAddressLengths(v4, v6);
        auto* address = ipv4 ? reinterpret_cast<sockaddr*>(&v4) : reinterpret_cast<sockaddr*>(&v6);
        auto  size    = static_cast<socklen_t>(ipv4 ? sizeof(v4) : sizeof(v6));
        auto  state   = std::make_unique<SocketState>();
        state->fd_    = socket(address->sa_family, datagram ? SOCK_DGRAM : SOCK_STREAM, 0);
        if (state->fd_ < 0) {
            return {errno, std::generic_category()};
        }
        if (const auto error = PrepareSocket(state->fd_)) {
            return error;
        }

        // Keep IPv4 and IPv6 bindings independent. UDP remains exclusive.
        const int enabled = 1;
        if ((!ipv4 &&
             setsockopt(state->fd_, IPPROTO_IPV6, IPV6_V6ONLY, &enabled, sizeof(enabled)) < 0) ||
            (!datagram &&
             setsockopt(state->fd_, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled)) < 0) ||
            bind(state->fd_, address, size) < 0 ||
            (!datagram && listen(state->fd_, SOMAXCONN) < 0) ||
            getsockname(state->fd_, address, &size) < 0) {
            return {errno, std::generic_category()};
        }
        state->listener_ = !datagram;
        state->datagram_ = datagram;
        port             = ntohs(ipv4 ? v4.sin_port : v6.sin6_port);
        id               = ++generation_;
        sockets_.emplace(id, std::move(state));
        return {};
    }

    /**
     * @brief Enable the next read or accept notification.
     * @param id Live socket generation.
     * @return Empty on success or the queue error.
     */
    std::error_code Read(std::uintptr_t id) override {
        auto& state = *sockets_.at(id);
        return Arm(id, state, state.interest_ | 1U);
    }

    /**
     * @brief Retain bytes and enable native write notifications.
     * @param id Live socket generation.
     * @param data Owned send buffer.
     * @return Empty on success or the queue error.
     */
    std::error_code Write(std::uintptr_t id, std::string&& data) override {
        auto& state = *sockets_.at(id);
        if (const auto error = Arm(id, state, state.interest_ | 2U)) {
            return error;
        }
        state.output_ = std::move(data);
        state.sent_   = 0;
        return {};
    }

    /**
     * @brief Convert one readiness notification into a socket completion.
     * @param timeoutMs Maximum wait in milliseconds.
     * @param event Receives the completed operation, if any.
     * @return Empty on success or an event queue error.
     */
    std::error_code Wait(int timeoutMs, IoEvent& event) override {
        std::uintptr_t id   = 0;
        unsigned       mask = 0;
        if (const auto error = queue_->Wait(timeoutMs, id, mask)) {
            return error;
        }
        if (id == kWakeId) {
            std::array<char, 64> bytes;
            while (read(wake_[0], bytes.data(), bytes.size()) < 0 && errno == EINTR) {
            }
            return {};
        }
        const auto found = sockets_.find(id);
        if (found == sockets_.end()) {
            return {};
        }
        auto& state = *found->second;
        mask &= state.interest_;
        event.socket_ = id;
        // Prefer a ready write when both directions are ready to drain backpressure.
        if (mask & 2U) {
            Send(state, event);
        } else if (mask & 1U) {
            Receive(state, event);
        }
        if (event.kind_ == IoEvent::Kind::NONE || event.kind_ == IoEvent::Kind::WRITE_PROGRESS) {
            return {};
        }
        if (const auto error = Arm(id, state, state.interest_ & ((mask & 2U) ? 1U : 2U))) {
            if (event.accepted_ != 0) {
                Close(event.accepted_);
            }
            event = {};
            return error;
        }
        return {};
    }

    /**
     * @brief Make the next readiness wait return. A full pipe already signals a wake.
     */
    void Wake() noexcept override {
        constexpr char signal = 0;
        while (write(wake_[1], &signal, sizeof(signal)) < 0 && errno == EINTR) {
        }
    }

    /**
     * @brief Close a socket and remove any retained poll entries.
     * @param id Socket generation, or zero.
     */
    void Close(std::uintptr_t id) noexcept override {
        const auto found = sockets_.find(id);
        if (found != sockets_.end()) {
            auto& state = *found->second;
            if (state.interest_ & 1U) {
                static_cast<void>(Arm(id, state, state.interest_ & ~1U));
            }
            if (state.interest_ & 2U) {
                static_cast<void>(Arm(id, state, state.interest_ & ~2U));
            }
            sockets_.erase(found);
        }
    }

private:

    /**
     * @brief Apply a changed interest direction and commit it on success.
     * @param id Socket generation.
     * @param state Native socket and current mask.
     * @param mask New interest mask.
     * @return Empty on success or the queue error.
     */
    std::error_code Arm(std::uintptr_t id, SocketState& state, unsigned mask) {
        if (state.interest_ != mask) {
            if (const auto error = queue_->Update(id, state.fd_, state.interest_, mask)) {
                return error;
            }
            state.interest_ = mask;
        }
        return {};
    }

    /**
     * @brief Attempt one accept or receive, retaining the UDP sender when applicable.
     * @param state Listening, stream, or datagram socket.
     * @param event Receives the result unless readiness was transient.
     */
    void Receive(SocketState& state, IoEvent& event) {
        if (state.listener_) {
            auto client = std::make_unique<SocketState>();
            bool needsPrepare = true;
#if defined(__linux__) && defined(SOCK_NONBLOCK) && defined(SOCK_CLOEXEC) && \
    (!defined(__ANDROID_API__) || __ANDROID_API__ >= 21)
            client->fd_ = accept4(state.fd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
            needsPrepare = client->fd_ < 0 && errno == ENOSYS;
#endif
            if (needsPrepare) {
                client->fd_ = accept(state.fd_, nullptr, nullptr);
            }
            if (client->fd_ < 0) {
                if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR &&
                    errno != ECONNABORTED) {
                    event.kind_  = IoEvent::Kind::ACCEPT;
                    event.error_ = {errno, std::generic_category()};
                }
                return;
            }
            event.kind_ = IoEvent::Kind::ACCEPT;
            if (needsPrepare) {
                if (const auto error = PrepareSocket(client->fd_)) {
                    event.error_ = error;
                    return;
                }
            }
            event.accepted_ = ++generation_;
            sockets_.emplace(event.accepted_, std::move(client));
            return;
        }

        state.peer_size_ = sizeof(state.peer_);
        const auto bytes = state.datagram_ ? recvfrom(
                                                 state.fd_,
                                                 input_.data(),
                                                 input_.size(),
                                                 0,
                                                 reinterpret_cast<sockaddr*>(&state.peer_),
                                                 &state.peer_size_)
                                           : recv(state.fd_, input_.data(), 16384, 0);
        if (bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            return;
        }
        event.kind_ = IoEvent::Kind::READ;
        if (bytes < 0) {
            event.error_ = {errno, std::generic_category()};
        } else {
            event.data_.assign(input_.data(), static_cast<std::size_t>(bytes));
        }
    }

    /**
     * @brief Send some pending bytes and keep the write armed until completion.
     * @param state Socket with a nonempty send buffer.
     * @param event Receives partial progress or the completed write.
     */
    void Send(SocketState& state, IoEvent& event) {
#ifdef MSG_NOSIGNAL
        constexpr int kFlags = MSG_NOSIGNAL;
#else
        constexpr int kFlags = 0;
#endif
        const auto bytes = state.datagram_ ? sendto(
                                                 state.fd_,
                                                 state.output_.data(),
                                                 state.output_.size(),
                                                 kFlags,
                                                 reinterpret_cast<const sockaddr*>(&state.peer_),
                                                 state.peer_size_)
                                           : send(
                                                 state.fd_,
                                                 state.output_.data() + state.sent_,
                                                 state.output_.size() - state.sent_,
                                                 kFlags);
        if (bytes < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                return;
            }
            event.error_ = {errno, std::generic_category()};
        } else {
            state.sent_ += static_cast<std::size_t>(bytes);
            if (!state.datagram_ && bytes > 0 && state.sent_ < state.output_.size()) {
                event.kind_ = IoEvent::Kind::WRITE_PROGRESS;
                return;
            }
            if (state.sent_ != state.output_.size()) {
                event.error_ = std::make_error_code(std::errc::io_error);
            }
        }
        state.output_ = {};
        event.kind_   = IoEvent::Kind::WRITE;
    }

    /**
     * @brief Native readiness queue.
     */
    std::unique_ptr<Readiness> queue_ = CreateReadiness();
    /**
     * @brief Read and write ends of the wake pipe.
     */
    std::array<int, 2> wake_;
    /**
     * @brief Live sockets.
     */
    std::unordered_map<std::uintptr_t, std::unique_ptr<SocketState>> sockets_;
    /**
     * @brief Last issued socket identity.
     */
    std::uintptr_t generation_ = kWakeId;
    /**
     * @brief Shared scratch buffer for one nonblocking receive.
     */
    std::array<char, 65536> input_;
};

}  // namespace

/**
 * @brief Construct the POSIX transport over the selected readiness queue.
 * @return Owned nonblocking transport.
 */
std::unique_ptr<Backend> CreateBackend() {
    return std::make_unique<PosixBackend>();
}

}  // namespace XOS::Service::Detail

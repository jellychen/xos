/**
 * @file client.cc
 * @brief Uses libssh2 on a timed connection with mandatory known-hosts verification.
 */

#include "client.h"
#include "core/completion.h"
#include "core/curl-transfer.h"
#include "core/io-payload.h"
#include "core/io-task.h"
#include "core/io-wait.h"
#include "common/files/util.h"
#include "common/functional/scope-exit.h"

#include <libssh2.h>

#include <algorithm>
#include <array>
#include <cerrno>

namespace Net::Detail {

/**
 * @brief Initialize libssh2 before starting the protocol reactor.
 */
void InitializeSshRuntime() {
    static const auto cleanup = [] {
        if (libssh2_init(0) != 0) {
            throw Error(ErrorKind::TRANSPORT, "libssh2 initialization failed");
        }
        return XOS::Common::ScopeExit([]() noexcept { libssh2_exit(); });
    }();
    static_cast<void>(cleanup);
}

}  // namespace Net::Detail

namespace Net {
namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Load a bounded credential or trust snapshot during client construction.
 * @param path File to read before submitting any network operations.
 * @param maxBytes Maximum bytes of credential material to retain.
 * @return Exact file contents.
 */
std::string ReadSettings(const std::filesystem::path& path, std::size_t maxBytes) {
    const auto data = XOS::Common::ReadFile(path, maxBytes);
    if (!data) {
        throw Error(
            ErrorKind::TRANSPORT,
            "Cannot load SSH trust or key file: " + data.GetError().message());
    }
    const auto& bytes = data.GetValue();
    return std::string(bytes.begin(), bytes.end());
}

/**
 * @brief Match a libssh2 session host-key type with the known-hosts type flag.
 * @param type Host-key type from libssh2_session_hostkey.
 * @return Matching known-hosts type flag.
 */
int KnownKeyType(int type) {
    switch (type) {
    case LIBSSH2_HOSTKEY_TYPE_RSA:       return LIBSSH2_KNOWNHOST_KEY_SSHRSA;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_256: return LIBSSH2_KNOWNHOST_KEY_ECDSA_256;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_384: return LIBSSH2_KNOWNHOST_KEY_ECDSA_384;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_521: return LIBSSH2_KNOWNHOST_KEY_ECDSA_521;
    case LIBSSH2_HOSTKEY_TYPE_ED25519:   return LIBSSH2_KNOWNHOST_KEY_ED25519;
    default: throw Error(ErrorKind::TRANSPORT, "Unsupported SSH server host-key type");
    }
}

/**
 * @brief Owns a nonblocking SSH session and its connection during one command.
 */
struct Transport {
    /**
     * @brief SSH session and its borrowed, reactor-owned TCP descriptor.
     */
    LIBSSH2_SESSION* session_ = nullptr;
    curl_socket_t    socket_  = CURL_SOCKET_BAD;

    /**
     * @brief Prepare libssh2 for nonblocking handshake and channel operations.
     * @param tcp Easy handle retaining an established TCP connection on the reactor.
     */
    explicit Transport(CURL* tcp) {
        Detail::CheckCurl(curl_easy_getinfo(tcp, CURLINFO_ACTIVESOCKET, &socket_));
        if (socket_ == CURL_SOCKET_BAD) {
            throw Error(ErrorKind::TRANSPORT, "SSH socket is unavailable");
        }
        session_ = libssh2_session_init();
        if (!session_) {
            throw std::bad_alloc();
        }
        libssh2_session_set_blocking(session_, 0);
    }

    /**
     * @brief Return EOF when libssh2 tries to read during aborted channel cleanup.
     * @param socket Socket supplied by libssh2.
     * @param buffer Unused destination.
     * @param size Requested byte count.
     * @param flags Receive flags.
     * @param state Unused libssh2 session context.
     * @return Zero, indicating end of input.
     */
    static ssize_t ClosedRead(
        [[maybe_unused]] libssh2_socket_t socket,
        [[maybe_unused]] void*            buffer,
        [[maybe_unused]] std::size_t      size,
        [[maybe_unused]] int              flags,
        [[maybe_unused]] void**           state) noexcept {
        return 0;
    }

    /**
     * @brief Report a closed writer to libssh2 during aborted channel cleanup.
     * @param socket Socket supplied by libssh2.
     * @param buffer Unused input.
     * @param size Requested byte count.
     * @param flags Send flags.
     * @param state Unused libssh2 session context.
     * @return Broken-pipe error without writing to the socket.
     */
    static ssize_t ClosedWrite(
        [[maybe_unused]] libssh2_socket_t socket,
        [[maybe_unused]] const void*      buffer,
        [[maybe_unused]] std::size_t      size,
        [[maybe_unused]] int              flags,
        [[maybe_unused]] void**           state) noexcept {
        return -EPIPE;
    }

    /**
     * @brief Dispose of the session without waiting for remote channel cleanup.
     */
    ~Transport() {
        libssh2_session_callback_set2(
            session_, LIBSSH2_CALLBACK_RECV, reinterpret_cast<libssh2_cb_generic*>(&ClosedRead));
        libssh2_session_callback_set2(
            session_, LIBSSH2_CALLBACK_SEND, reinterpret_cast<libssh2_cb_generic*>(&ClosedWrite));
        libssh2_session_free(session_);
    }

    /**
     * @brief Suspend until the requested libssh2 socket direction becomes ready.
     * @param deadline Optional deadline for SSH negotiation and authentication.
     * @return Socket readiness awaitable.
     */
    Detail::IoWait Wait(Clock::time_point deadline = Clock::time_point::max()) const {
        CheckHandshakeDeadline(deadline);
        const auto directions = libssh2_session_block_directions(session_);
        const auto events     = static_cast<short>(
            ((directions & LIBSSH2_SESSION_BLOCK_INBOUND) ? CURL_WAIT_POLLIN : 0) |
            ((directions & LIBSSH2_SESSION_BLOCK_OUTBOUND) ? CURL_WAIT_POLLOUT : 0));
        auto wait =
            Detail::AwaitSocket(socket_, events ? events : static_cast<short>(CURL_WAIT_POLLIN));
        // Periodically recheck libssh2 when it does not publish a block direction.
        wait.wake_ = events ? deadline
                            : std::min(deadline, Clock::now() + std::chrono::milliseconds(20));
        return wait;
    }

    /**
     * @brief Enforce the connection budget independently of the command execution deadline.
     * @param deadline End of the SSH connection and authentication budget.
     * @throws Error If the connection budget expired.
     */
    static void CheckHandshakeDeadline(Clock::time_point deadline) {
        if (Clock::now() >= deadline) {
            throw Error(ErrorKind::TIMEOUT, "SSH connection timed out");
        }
    }
};

/**
 * @brief Check whether a libssh2 operation needs further readiness.
 * @param code Status from the attempted operation.
 * @param label Diagnostic for permanent failure.
 * @return True when complete, false when it would block.
 */
bool Done(int code, const char* label) {
    if (code == LIBSSH2_ERROR_EAGAIN) {
        return false;
    }
    if (code != 0) {
        throw Error(ErrorKind::TRANSPORT, label, code);
    }
    return true;
}

/**
 * @brief Check the server key against caller-controlled known hosts before authentication.
 * @param transport Live SSH session after handshake.
 * @param host Unbracketed hostname or IP address.
 * @param port SSH port used for OpenSSH host matching.
 * @param contents Loaded known-hosts text.
 */
void VerifyHost(
    const Transport&   transport,
    const std::string& host,
    std::uint16_t      port,
    std::string_view   contents) {
    const std::unique_ptr<LIBSSH2_KNOWNHOSTS, decltype(&libssh2_knownhost_free)> hosts(
        libssh2_knownhost_init(transport.session_), libssh2_knownhost_free);
    if (!hosts) {
        throw std::bad_alloc();
    }
    while (!contents.empty()) {
        const auto delimiter = contents.find('\n');
        const auto size = delimiter == std::string_view::npos ? contents.size() : delimiter + 1;
        const auto line = contents.substr(0, size);
        if (libssh2_knownhost_readline(
                hosts.get(), line.data(), line.size(), LIBSSH2_KNOWNHOST_FILE_OPENSSH) < 0) {
            throw Error(ErrorKind::TRANSPORT, "Invalid SSH known-hosts entry");
        }
        contents.remove_prefix(size);
    }
    std::size_t length = 0;
    int         type   = 0;
    const auto* key    = libssh2_session_hostkey(transport.session_, &length, &type);
    if (!key ||
        libssh2_knownhost_checkp(
            hosts.get(),
            host.c_str(),
            port,
            key,
            length,
            LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW | KnownKeyType(type),
            nullptr) != LIBSSH2_KNOWNHOST_CHECK_MATCH) {
        throw Error(ErrorKind::TRANSPORT, "SSH server host key was not verified");
    }
}

/**
 * @brief Read one channel stream without delaying progress on the other stream.
 * @param channel Live SSH command channel.
 * @param stream SSH stream identifier.
 * @param output Destination accumulating this stream.
 * @param limit Remaining byte capacity shared by both streams.
 * @param reservation Shared payload allowance pinned through command completion.
 * @return True if bytes were read.
 */
bool Read(
    LIBSSH2_CHANNEL*            channel,
    int                         stream,
    std::string&                output,
    std::size_t                 limit,
    Detail::PayloadReservation& reservation) {
    std::array<char, 8192> bytes;
    const auto count = libssh2_channel_read_ex(channel, stream, bytes.data(), bytes.size());
    if (count < 0 && count != LIBSSH2_ERROR_EAGAIN) {
        throw Error(ErrorKind::TRANSPORT, "SSH output read failed", static_cast<int>(count));
    }
    if (count <= 0) {
        return false;
    }
    if (static_cast<std::size_t>(count) > limit) {
        throw Error(ErrorKind::RESPONSE_TOO_LARGE, "SSH output exceeded the configured limit");
    }
    if (!reservation.TryAdd(static_cast<std::size_t>(count))) {
        throw Error(ErrorKind::BACKPRESSURE, "SSH output payload budget reached");
    }
    output.append(bytes.data(), static_cast<std::size_t>(count));
    return true;
}

/**
 * @brief Connect, authenticate and run one SSH command without blocking the I/O worker.
 * @param options Shared account and transport configuration.
 * @param knownHosts Known-hosts text loaded during client construction.
 * @param privateKey Private key loaded during client construction, or empty for password auth.
 * @param host Absolute hostname or numeric address.
 * @param command Command to execute.
 * @param port SSH port.
 * @param stop Optional cancellation token for the TCP connect.
 * @return Suspended command operation.
 */
Detail::IoTask<SshResult> RunCommand(
    std::shared_ptr<const TransferOptions> options,
    std::shared_ptr<const std::string>     knownHosts,
    std::shared_ptr<const std::string>     privateKey,
    std::string                            host,
    std::string                            command,
    std::uint16_t                          port,
    Net::StopToken                        stop) {
    const auto connectDeadline = Detail::Deadline(options->connect_timeout_);
    const auto authority       = host.find(':') == std::string::npos ? host : "[" + host + "]";
    char       error[CURL_ERROR_SIZE]{};
    auto       handle = Detail::ConfigureTransfer(
        *options, "http://" + authority + ":" + std::to_string(port), "http", stop, error);
    Detail::SetOption(handle.get(), CURLOPT_PROXY, "");
    Detail::SetOption(handle.get(), CURLOPT_CONNECT_ONLY, 1L);
    std::shared_ptr<CURL> tcp(std::move(handle));
    Detail::CheckTransferResult((co_await Detail::AwaitConnection(tcp)).first, error, stop);
    const Transport transport(tcp.get());
    auto*           session = transport.session_;
    while (!Done(libssh2_session_handshake(session, transport.socket_), "SSH handshake failed")) {
        co_await transport.Wait(connectDeadline);
    }
    Transport::CheckHandshakeDeadline(connectDeadline);
    VerifyHost(transport, host, port, *knownHosts);
    const auto usernameLength = static_cast<unsigned int>(options->username_.size());
    if (privateKey->empty()) {
        while (!Done(
            libssh2_userauth_password_ex(
                session,
                options->username_.c_str(),
                usernameLength,
                options->password_.c_str(),
                static_cast<unsigned int>(options->password_.size()),
                nullptr),
            "SSH password authentication failed")) {
            co_await transport.Wait(connectDeadline);
        }
    } else {
        while (!Done(
            libssh2_userauth_publickey_frommemory(
                session,
                options->username_.c_str(),
                usernameLength,
                nullptr,
                0,
                privateKey->data(),
                privateKey->size(),
                options->key_passphrase_.c_str()),
            "SSH private-key authentication failed")) {
            co_await transport.Wait(connectDeadline);
        }
    }
    Transport::CheckHandshakeDeadline(connectDeadline);

    LIBSSH2_CHANNEL* channel = nullptr;
    while (!(channel = libssh2_channel_open_session(session))) {
        if (Done(libssh2_session_last_errno(session), "SSH command channel could not be opened")) {
            throw Error(ErrorKind::TRANSPORT, "SSH command channel is missing");
        }
        co_await transport.Wait();
    }
    while (!Done(
        libssh2_channel_process_startup(
            channel, "exec", 4, command.data(), static_cast<unsigned int>(command.size())),
        "SSH command was rejected")) {
        co_await transport.Wait();
    }
    while (!Done(libssh2_channel_send_eof(channel), "SSH stdin could not be closed")) {
        co_await transport.Wait();
    }

    SshResult                  result;
    Detail::PayloadReservation reservation(Detail::IoPayloadBudget());
    for (unsigned int batches = 0;; ++batches) {
        const auto first = Read(
            channel,
            0,
            result.stdout_,
            options->max_bytes_ - result.stdout_.size() - result.stderr_.size(),
            reservation);
        const auto second = Read(
            channel,
            SSH_EXTENDED_DATA_STDERR,
            result.stderr_,
            options->max_bytes_ - result.stdout_.size() - result.stderr_.size(),
            reservation);
        if (!first && !second) {
            if (libssh2_channel_eof(channel)) {
                break;
            }
            co_await transport.Wait();
        } else if (batches % 16 == 15) {
            co_await Detail::AwaitTime(Clock::now());
        }
    }
    while (!Done(libssh2_channel_close(channel), "SSH channel close failed")) {
        co_await transport.Wait();
    }
    result.exit_status_ = libssh2_channel_get_exit_status(channel);
    co_return result;
}

}  // namespace

/**
 * @brief Validate SSH settings and retain them for independent commands.
 * @param options SSH authentication, trust and deadline settings.
 */
SshClient::SshClient(TransferOptions options) {
    Detail::ValidateTransferOptions(options);
    if (options.known_hosts_.empty() || options.username_.empty() ||
        (options.password_.empty() && options.private_key_.empty()) ||
        options.username_.size() > 4096 || options.password_.size() > 4096) {
        throw std::invalid_argument(
            "SSH requires known hosts, a username and a password or private key");
    }
    known_hosts_ =
        std::make_shared<const std::string>(ReadSettings(options.known_hosts_, 4 * 1024 * 1024));
    private_key_ = std::make_shared<const std::string>(
        options.private_key_.empty() ? std::string{}
                                     : ReadSettings(options.private_key_, 1024 * 1024));
    options_ = std::make_shared<const TransferOptions>(std::move(options));
}

/**
 * @brief Open a verified SSH session, run one command and read its output.
 * @param host Hostname or numeric IP address.
 * @param command Explicit remote command.
 * @param port SSH TCP port.
 * @param stop Optional cancellation token.
 * @return Standard output, standard error and exit status.
 */
SshResult SshClient::Execute(
    std::string_view host,
    std::string_view command,
    std::uint16_t    port,
    Net::StopToken  stop) const {
    return ExecuteAsync(host, command, port, stop).get();
}

/**
 * @brief Execute an SSH command on the shared I/O reactor.
 * @param host SSH server name copied before returning.
 * @param command Remote command copied before returning.
 * @param port SSH TCP port.
 * @param stop Optional cancellation token.
 * @return Future for standard output, standard error and exit status.
 */
std::future<SshResult> SshClient::ExecuteAsync(
    std::string_view host,
    std::string_view command,
    std::uint16_t    port,
    Net::StopToken  stop) const {
    return Detail::SubmitFuture<SshResult>([&](auto completion) {
        StartExecute(host, command, port, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param host SSH hostname or numeric address copied before return.
 * @param command Command line copied before return.
 * @param onComplete Owned callback for the completed outcome.
 * @param port SSH server TCP port.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> SshClient::ExecuteWithCallback(
    std::string_view host,
    std::string_view command,
    AsyncCallback<SshResult> onComplete,
    std::uint16_t port,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<SshResult>(std::move(onComplete), [&](auto completion) {
        StartExecute(host, command, port, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param host SSH hostname or numeric address copied before return.
 * @param command Command line copied before return.
 * @param port SSH server TCP port.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void SshClient::StartExecute(
    std::string_view host,
    std::string_view command,
    std::uint16_t port,
    Net::StopToken stop,
    Detail::Completion<SshResult> completion) const {
    if (host.empty() || port == 0 ||
        host.find_first_of("/?#@\\[] \r\n") != std::string_view::npos ||
        host.find('\0') != std::string_view::npos || command.empty() || command.size() > 65535 ||
        command.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid SSH host or command");
    }
    RunCommand(
               options_,
               known_hosts_,
               private_key_,
               std::string(host),
               std::string(command),
               port,
               stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

}  // namespace Net

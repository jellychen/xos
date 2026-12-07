/**
 * @file server.cc
 * @brief Implements SSH transport, password authentication, and one session channel.
 */

#include "native-crypto.h"
#include "wire.h"
#include "../sftp/sftp.h"

#include <algorithm>

namespace XOS::Service::Detail {
namespace {

constexpr std::string_view kKex             = "ecdh-sha2-nistp256";
constexpr std::string_view kHost            = "ecdsa-sha2-nistp256";
constexpr std::string_view kCipher          = "aes128-ctr";
constexpr std::string_view kMac             = "hmac-sha2-256";
constexpr std::uint32_t    kChannelWindow   = 256 * 1024;
constexpr std::uint32_t    kChannelPacket   = 32768;
constexpr std::uint32_t    kTransportPacket = 35000;

/**
 * @brief Determine whether a peer name-list offers the server's algorithm.
 * @param names Borrowed SSH name-list.
 * @param algorithm Exactly supported name.
 * @return True when the algorithm is listed.
 */
bool HasAlgorithm(std::string_view names, std::string_view algorithm) {
    while (!names.empty()) {
        const auto comma = names.find(',');
        if (names.substr(0, comma) == algorithm) {
            return true;
        }
        if (comma == names.npos) {
            break;
        }
        names.remove_prefix(comma + 1);
    }
    return false;
}

/**
 * @brief Implements the single encrypted session channel of an accepted connection.
 */
class SshServerSession final : public SshSession {
public:

    /**
     * @brief Borrow listener-owned identity and protocol callbacks.
     * @param key Native P-256 host private key.
     * @param auth Login callback.
     * @param command Optional exec callback.
     * @param files Optional immutable SFTP snapshot.
     */
    SshServerSession(
        SshHostKey                         key,
        const EventLoop::SshAuthenticator& auth,
        const EventLoop::SshCommand&       command,
        const EventLoop::SftpFiles*        files)
        : key_(key), auth_(auth), command_(command), files_(files) {
    }

    /**
     * @brief Consume complete SSH transport packets and flush channel output.
     * @param input Bytes not yet consumed.
     * @param output Pending transport output.
     * @return True to close after pending writes.
     */
    bool Process(std::string& input, std::string& output) override {
        if (client_id_.empty()) {
            const auto end = input.find('\n');
            if (end == input.npos) {
                return input.size() >= 255;
            }
            if (end == 0 || end >= 255 || input[end - 1] != '\r' ||
                !input.starts_with("SSH-2.0-") ||
                std::ranges::any_of(
                    std::string_view(input).substr(0, end - 1),
                    [](unsigned char ch) { return ch < 32 || ch >= 127; })) {
                return true;
            }
            client_id_.assign(input, 0, end - 1);
            input.erase(0, end + 1);
            if (!Begin(output)) {
                return true;
            }
        }
        std::size_t consumed = 0;
        while (consumed < input.size()) {
            const auto view  = std::string_view(input).substr(consumed);
            const auto block = encrypted_rx_ ? 16U : 8U;
            const auto mac   = encrypted_rx_ ? 32U : 0U;
            if (header_.empty()) {
                if (view.size() < block) {
                    break;
                }
                header_.assign(view.substr(0, block));
                if (encrypted_rx_ && !crypto_.Crypt(header_, false)) {
                    return true;
                }
            }
            std::string_view header = header_;
            std::uint32_t    size   = 0;
            if (!ReadSsh32(header, size) || size < block - 4 || size > kTransportPacket ||
                ((size + 4) % block) != 0) {
                return true;
            }
            if (view.size() < size + 4 + mac) {
                break;
            }
            std::string rest(view.substr(block, size + 4 - block));
            if (encrypted_rx_ && !crypto_.Crypt(rest, false)) {
                return true;
            }
            auto packet = std::exchange(header_, {});
            packet.append(rest);
            if (encrypted_rx_ && !crypto_.Verify(rx_seq_, packet, view.substr(size + 4, mac))) {
                return true;
            }
            ++rx_seq_;
            consumed += size + 4 + mac;
            received_ += size + 4 + mac;
            const auto padding = static_cast<unsigned char>(packet[4]);
            if (padding < 4 || padding >= size - 1 || received_ >= 512ULL * 1024 * 1024) {
                return true;
            }
            const auto payload = std::string_view(packet).substr(5, size - 1 - padding);
            if (skip_next_) {
                skip_next_ = false;
                continue;
            }
            if (!Handle(payload, output) || !Flush(output) || output.size() > kChannelWindow * 2) {
                return true;
            }
        }
        input.erase(0, consumed);
        return !Flush(output);
    }

private:

    /**
     * @brief Build and send the server KEXINIT.
     * @param output Transport output.
     * @return True on successful RNG and packet framing.
     */
    bool Begin(std::string& output) {
        std::string cookie(16, '\0');
        if (!SshCrypto::Random(cookie)) {
            return false;
        }
        server_kex_ = std::string(1, char{20}) + cookie;
        for (const auto algorithm :
             {kKex,
              kHost,
              kCipher,
              kCipher,
              kMac,
              kMac,
              std::string_view("none"),
              std::string_view("none"),
              std::string_view{},
              std::string_view{}}) {
            PutSshString(server_kex_, algorithm);
        }
        server_kex_.append(5, '\0');
        return Send(output, server_kex_);
    }

    /**
     * @brief Validate negotiated names and remember the client KEXINIT transcript.
     * @param packet Complete SSH payload beginning with KEXINIT.
     * @return True if the required algorithms are available.
     */
    bool Negotiate(std::string_view packet) {
        if (packet.size() < 17) {
            return false;
        }
        auto             args = packet.substr(17);
        std::string_view names;
        bool             firstMatches = true;
        for (const auto algorithm :
             {kKex,
              kHost,
              kCipher,
              kCipher,
              kMac,
              kMac,
              std::string_view("none"),
              std::string_view("none"),
              std::string_view{},
              std::string_view{}}) {
            if (!ReadSshString(args, names) ||
                (!algorithm.empty() && !HasAlgorithm(names, algorithm))) {
                return false;
            }
            if ((algorithm == kKex || algorithm == kHost) &&
                names.substr(0, names.find(',')) != algorithm) {
                firstMatches = false;
            }
        }
        if (args.size() != 5) {
            return false;
        }
        skip_next_  = args.front() != 0 && !firstMatches;
        client_kex_ = packet;
        return true;
    }

    /**
     * @brief Perform ECDH and send the signed exchange reply and NEWKEYS.
     * @param args Client ECDHINIT fields.
     * @param output Transport output.
     * @return True when the new traffic keys are established.
     */
    bool Establish(std::string_view args, std::string& output) {
        std::string_view peer;
        if (!ReadSshString(args, peer) || !args.empty()) {
            return false;
        }
        std::string local;
        const auto  shared = SshCrypto::Exchange(peer, local);
        const auto  pub    = SshCrypto::Public(key_);
        if (shared.size() != 32 || pub.empty()) {
            return false;
        }
        std::string secret;
        PutSshInteger(secret, shared);
        std::string host;
        PutSshString(host, kHost);
        PutSshString(host, "nistp256");
        PutSshString(host, pub);
        std::string transcript;
        for (const auto bytes :
             {std::string_view(client_id_),
              kSshIdentification,
              std::string_view(client_kex_),
              std::string_view(server_kex_),
              std::string_view(host),
              peer,
              std::string_view(local)}) {
            PutSshString(transcript, bytes);
        }
        transcript.append(secret);
        const auto hash = SshCrypto::Hash(transcript);
        if (hash.size() != 32) {
            return false;
        }
        const auto signature = SshCrypto::Sign(key_, hash);
        if (signature.empty() || !crypto_.Establish(secret, hash)) {
            return false;
        }
        std::string reply(1, char{31});
        PutSshString(reply, host);
        PutSshString(reply, local);
        PutSshString(reply, signature);
        if (!Send(output, reply) || !Send(output, "\x15")) {
            return false;
        }
        encrypted_tx_ = true;
        return true;
    }

    /**
     * @brief Build one binary SSH packet, applying directional encryption and integrity.
     * @param output Transport write queue.
     * @param payload SSH message bytes, including the type.
     * @return True on success.
     */
    bool Send(std::string& output, std::string_view payload) {
        const auto block = encrypted_tx_ ? 16 : 8;
        auto       pad   = static_cast<std::size_t>(block) - ((payload.size() + 5) % block);
        if (pad < 4) {
            pad += block;
        }
        std::string padding(pad, '\0');
        if (encrypted_tx_ && !SshCrypto::Random(padding)) {
            return false;
        }
        std::string packet;
        PutSsh32(packet, static_cast<std::uint32_t>(payload.size() + pad + 1));
        packet.push_back(static_cast<char>(pad));
        packet.append(payload).append(padding);
        const auto sequence = tx_seq_++;
        if (encrypted_tx_) {
            const auto tag = crypto_.Tag(sequence, packet);
            if (tag.size() != 32 || !crypto_.Crypt(packet, true)) {
                return false;
            }
            output.append(packet).append(tag);
        } else {
            output.append(packet);
        }
        return true;
    }

    /**
     * @brief Dispatch transport, authentication, and supported connection-layer messages.
     * @param packet Verified SSH message.
     * @param output Transport write queue.
     * @return True when the session can continue.
     */
    bool Handle(std::string_view packet, std::string& output) {
        const auto type = static_cast<unsigned char>(packet.front());
        auto       args = packet.substr(1);
        if (type == 1) {
            return false;
        }
        if (type == 2 || type == 4) {
            return true;
        }
        if (!encrypted_rx_) {
            if (client_kex_.empty()) {
                return type == 20 && Negotiate(packet);
            }
            if (!encrypted_tx_) {
                return type == 30 && Establish(args, output);
            }
            encrypted_rx_ = type == 21 && args.empty();
            return encrypted_rx_;
        }
        if (!authenticated_) {
            if (type == 5 && !auth_service_) {
                std::string_view service;
                if (!ReadSshString(args, service) || !args.empty() || service != "ssh-userauth") {
                    return false;
                }
                std::string reply(1, char{6});
                PutSshString(reply, service);
                auth_service_ = true;
                return Send(output, reply);
            }
            return type == 50 && auth_service_ && Authenticate(args, output);
        }
        if (type == 80) {
            std::string_view request;
            return ReadSshString(args, request) && !args.empty() &&
                   (args.front() == '\0' || Send(output, "\x52"));
        }
        if (type == 90) {
            return Open(args, output);
        }
        std::uint32_t id = 0;
        if (!channel_ || !ReadSsh32(args, id) || id != 0) {
            return false;
        }
        if (type == 93) {
            std::uint32_t window = 0;
            if (!ReadSsh32(args, window) || window > UINT32_MAX - remote_window_) {
                return false;
            }
            remote_window_ += window;
            return true;
        }
        if (type == 94 && sftp_) {
#if XOS_SERVICE_SFTP
            std::string_view data;
            if (!ReadSshString(args, data) || !args.empty() || data.size() > kChannelPacket) {
                return false;
            }
            sftp_input_.append(data);
            std::string adjust(1, char{93});
            PutSsh32(adjust, remote_);
            PutSsh32(adjust, static_cast<std::uint32_t>(data.size()));
            return sftp_->Process(sftp_input_, channel_output_) && Send(output, adjust);
#else
            return false;
#endif
        }
        if (type == 98) {
            return Request(args, output);
        }
        if (type == 97) {
            if (!close_sent_) {
                std::string close(1, char{97});
                PutSsh32(close, remote_);
                static_cast<void>(Send(output, close));
            }
            return false;
        }
        if (type == 96 && sftp_) {
            peer_eof_ = true;
        }
        return type == 96 || type == 99 || type == 100;
    }

    /**
     * @brief Perform password authentication only after the encrypted userauth service is active.
     * @param args USERAUTH_REQUEST fields.
     * @param output Transport write queue.
     * @return True unless malformed input or the attempt limit ends the connection.
     */
    bool Authenticate(std::string_view args, std::string& output) {
        std::string_view user;
        std::string_view service;
        std::string_view method;
        if (!ReadSshString(args, user) || !ReadSshString(args, service) ||
            !ReadSshString(args, method) || user.empty() || user.size() > 256 ||
            user.find('\0') != user.npos || service != "ssh-connection" || ++attempts_ > 6) {
            return false;
        }
        if (method == "password") {
            std::string_view password;
            if (args.empty() || args.front() != '\0') {
                return false;
            }
            args.remove_prefix(1);
            if (!ReadSshString(args, password) || !args.empty() || password.size() > 1024) {
                return false;
            }
            if (auth_(user, password)) {
                authenticated_ = true;
                user_          = user;
                return Send(output, "\x34");
            }
        }
        std::string reply(1, char{51});
        PutSshString(reply, "password");
        reply.push_back('\0');
        return Send(output, reply);
    }

    /**
     * @brief Accept a single session channel and advertise bounded flow-control limits.
     * @param args CHANNEL_OPEN fields.
     * @param output Transport write queue.
     * @return True when a response was queued.
     */
    bool Open(std::string_view args, std::string& output) {
        std::string_view kind;
        std::uint32_t    id      = 0;
        std::uint32_t    window  = 0;
        std::uint32_t    maximum = 0;
        if (!ReadSshString(args, kind) || !ReadSsh32(args, id) || !ReadSsh32(args, window) ||
            !ReadSsh32(args, maximum)) {
            return false;
        }
        if (channel_ || kind != "session" || maximum < 1024 || !args.empty()) {
            std::string failure(1, char{92});
            PutSsh32(failure, id);
            PutSsh32(failure, 1);
            PutSshString(failure, "Only one session channel is available");
            PutSshString(failure, {});
            return Send(output, failure);
        }
        remote_        = id;
        remote_window_ = window;
        remote_packet_ = maximum;
        channel_       = true;
        std::string reply(1, char{91});
        PutSsh32(reply, remote_);
        PutSsh32(reply, 0);
        PutSsh32(reply, kChannelWindow);
        PutSsh32(reply, kChannelPacket);
        return Send(output, reply);
    }

    /**
     * @brief Dispatch an exec request or start the SFTP subsystem.
     * @param args CHANNEL_REQUEST fields following the channel ID.
     * @param output Transport write queue.
     * @return True when the request can be answered.
     */
    bool Request(std::string_view args, std::string& output) {
        std::string_view kind;
        if (!ReadSshString(args, kind) || args.empty()) {
            return false;
        }
        const bool wantsReply = args.front() != 0;
        args.remove_prefix(1);
        bool accepted = false;
        if (!started_) {
            std::string_view request;
            if (kind == "exec" && command_ && ReadSshString(args, request) && args.empty()) {
                auto result = command_(user_, request);
                if (result.output_.size() > 512 * 1024) {
                    return false;
                }
                channel_output_ = std::move(result.output_);
                exit_           = result.status_;
                accepted        = true;
            }
#if XOS_SERVICE_SFTP
            if (kind == "subsystem" && files_ != nullptr && ReadSshString(args, request) &&
                args.empty() && request == "sftp") {
                sftp_    = std::make_unique<SftpSession>(*files_);
                accepted = true;
            }
#endif
            started_ = accepted;
        }
        if (wantsReply) {
            std::string reply(1, static_cast<char>(accepted ? 99 : 100));
            PutSsh32(reply, remote_);
            return Send(output, reply);
        }
        return true;
    }

    /**
     * @brief Drain pending channel output within the peer's window and packet size.
     * @param output Transport write queue.
     * @return True on successful progress or temporary backpressure.
     */
    bool Flush(std::string& output) {
        std::size_t sent = 0;
        while (sent < channel_output_.size() && remote_window_ != 0 &&
               output.size() < kChannelWindow) {
            const auto size = std::min<std::size_t>(
                {channel_output_.size() - sent, remote_window_, remote_packet_ - 9, 24000});
            std::string reply(1, char{94});
            PutSsh32(reply, remote_);
            PutSshString(reply, std::string_view(channel_output_).substr(sent, size));
            if (!Send(output, reply)) {
                return false;
            }
            sent += size;
            remote_window_ -= static_cast<std::uint32_t>(size);
        }
        channel_output_.erase(0, sent);
        if (started_ && (command_ || peer_eof_) && channel_output_.empty() && !close_sent_) {
            if (command_) {
                std::string status(1, char{98});
                PutSsh32(status, remote_);
                PutSshString(status, "exit-status");
                status.push_back('\0');
                PutSsh32(status, exit_);
                if (!Send(output, status)) {
                    return false;
                }
            }
            std::string close(1, char{96});
            PutSsh32(close, remote_);
            if (!Send(output, close)) {
                return false;
            }
            close.front() = char{97};
            close_sent_   = true;
            return Send(output, close);
        }
        return true;
    }

    /**
     * @brief Borrowed listener key.
     */
    SshHostKey key_;
    /**
     * @brief Borrowed authentication policy.
     */
    const EventLoop::SshAuthenticator& auth_;
    /**
     * @brief Borrowed exec handler.
     */
    const EventLoop::SshCommand& command_;
    /**
     * @brief Borrowed optional SFTP snapshot.
     */
    const EventLoop::SftpFiles* files_;
    /**
     * @brief Negotiated packet crypto.
     */
    SshCrypto crypto_;
    /**
     * @brief SSH identification without CRLF.
     */
    std::string client_id_;
    /**
     * @brief Signed server KEXINIT payload.
     */
    std::string server_kex_;
    /**
     * @brief Signed client KEXINIT payload.
     */
    std::string client_kex_;
    /**
     * @brief First decrypted block of a pending packet.
     */
    std::string header_;
    /**
     * @brief Authenticated login name.
     */
    std::string user_;
    /**
     * @brief Application data pending output window.
     */
    std::string channel_output_;
#if XOS_SERVICE_SFTP
    /**
     * @brief Active optional SFTP subsystem.
     */
    std::unique_ptr<SftpSession> sftp_;
    /**
     * @brief Partial SFTP requests.
     */
    std::string sftp_input_;
#else
    static constexpr bool sftp_ = false;
#endif
    /**
     * @brief Bytes received under current connection keys.
     */
    std::uint64_t received_ = 0;
    /**
     * @brief Incoming SSH packet sequence.
     */
    std::uint32_t rx_seq_ = 0;
    /**
     * @brief Outgoing SSH packet sequence.
     */
    std::uint32_t tx_seq_ = 0;
    /**
     * @brief Peer channel ID.
     */
    std::uint32_t remote_ = 0;
    /**
     * @brief Peer channel window.
     */
    std::uint32_t remote_window_ = 0;
    /**
     * @brief Peer maximum channel packet.
     */
    std::uint32_t remote_packet_ = 0;
    /**
     * @brief Application command exit status.
     */
    std::uint32_t exit_ = 0;
    /**
     * @brief Authentication requests.
     */
    unsigned attempts_ = 0;
    /**
     * @brief Incoming NEWKEYS received.
     */
    bool encrypted_rx_ = false;
    /**
     * @brief Outgoing NEWKEYS sent.
     */
    bool encrypted_tx_ = false;
    /**
     * @brief Ignore an incorrect optimistic KEX packet.
     */
    bool skip_next_ = false;
    /**
     * @brief User authentication service was accepted.
     */
    bool auth_service_ = false;
    /**
     * @brief Application accepted the user.
     */
    bool authenticated_ = false;
    /**
     * @brief One session channel is open.
     */
    bool channel_ = false;
    /**
     * @brief Exec or SFTP started.
     */
    bool started_ = false;
    /**
     * @brief The SFTP client has finished sending requests.
     */
    bool peer_eof_ = false;
    /**
     * @brief Server sent CHANNEL_CLOSE.
     */
    bool close_sent_ = false;
};

}  // namespace

/**
 * @brief Construct one SSH transport state machine.
 * @param key Borrowed persistent host key.
 * @param auth Borrowed authentication callback.
 * @param command Borrowed exec handler, or empty.
 * @param files Borrowed SFTP files, or null.
 * @return Owned socket-session state.
 */
std::unique_ptr<SshSession> StartSshSession(
    SshHostKey                         key,
    const EventLoop::SshAuthenticator& auth,
    const EventLoop::SshCommand&       command,
    const EventLoop::SftpFiles*        files) {
    return std::make_unique<SshServerSession>(key, auth, command, files);
}

}  // namespace XOS::Service::Detail

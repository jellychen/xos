/**
 * @file capacity.cc
 * @brief Runs many real connections on one load-generator loop without a thread per client.
 */

#include "comet/comet.h"
#include "comet/backend/stream-transport.h"
#include "comet/backend/uv/uv-error.h"
#include "comet/protocol/parser.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <future>
#include <limits>
#include <mutex>
#include <stdexcept>

namespace {

using namespace XOS::Comet;
using namespace XOS::Comet::Detail;
using namespace std::chrono_literals;

/**
 * @brief Known payloads checked at every client in a loopback run.
 */
constexpr std::string_view kText = "Comet loopback payload";
constexpr char             kBinary[] =
    "\0\x7f\0"
    "0123456789012345678901234567890123456789012345678901234567890123"
    "\0\x7f\0"
    "0123456789012345678901234567890123456789012345678901234567890123";
constexpr std::string_view kBinaryView{kBinary, sizeof(kBinary) - 1};
constexpr std::uint64_t    kSampleTimeoutMs = 10000;

/**
 * @brief Protocol input and authentication state of a generated client.
 */
struct Slot {
    /**
     * @brief Parser, first connection timestamp, and successful server authentication marker.
     */
    Parser        parser_;
    std::uint64_t started_ = 0;
    bool          online_  = false;
    std::uint32_t sample_  = 0;
};

/**
 * @brief Runs one native I/O loop for a configurable set of synthetic clients.
 */
class Generator final : public TransportObserver {
public:

    /**
     * @brief Configure a load run.
     * @param protocol Native transport.
     * @param endpoint Target.
     * @param count Number of connections.
     * @param prefix Unique session prefix.
     * @param token Passphrase.
     * @param holdMs Time to keep authenticated connections live.
     */
    Generator(
        TransportProtocol protocol,
        const Endpoint&   endpoint,
        std::size_t       count,
        std::string_view  prefix,
        std::string_view  token,
        std::uint64_t     holdMs)
        : endpoint_(endpoint),
          slots_(count),
          prefix_(prefix),
          token_(token),
          hold_ms_(holdMs),
          transport_(
              protocol == TransportProtocol::TCP ? MakeTcp(loop_, *this, count, 4096)
                                                 : MakeKcp(loop_, *this, count, 4096)) {
    }

    /**
     * @brief Establish all connections, then hold them for the requested interval.
     * @param server Optional local server used to check real broadcast delivery and online count.
     * @return True if all sessions authenticated and stayed online.
     */
    bool Run(Server* server = nullptr) {
        server_ = server;
        start_  = loop_.Now();
        loop_.Wake();
        formation_timer_ = loop_.After(120000, [this] {
            formation_timer_ = Loop::no_timer_;
            timeout_         = true;
            loop_.Halt();
        });
        const auto error = loop_.Run([this] { DialBatch(); });
        loop_.Cancel(formation_timer_);
        loop_.Cancel(dial_timer_);
        loop_.Cancel(hold_timer_);
        loop_.Cancel(sample_timer_);
        const auto serverOnline = server_ ? server_->GetOnlineCount() : 0;
        const bool healthy = !error && !timeout_ && failures_ == 0 && online_ == slots_.size() &&
                             (!server_ || serverOnline == slots_.size()) &&
                             (!CheckBroadcasts() || (samples_ >= 2 && CompleteSample()));
        if (server_) {
            std::printf(
                "server_online=%zu broadcast_samples=%u broadcast_deliveries=%llu "
                "max_sample_delivery_ms=%llu max_sample_timer_lateness_ms=%llu\n",
                serverOnline,
                samples_,
                static_cast<unsigned long long>(verified_pushes_),
                static_cast<unsigned long long>(max_sample_delivery_ms_),
                static_cast<unsigned long long>(max_sample_timer_lateness_ms_));
            if (CheckBroadcasts() && !CompleteSample()) {
                ReportSample();
            }
        }
        transport_->Stop();
        loop_.Drain();
        const auto sockets = SocketCount();
        const auto timers  = loop_.PendingTimers();
        std::printf("generator_drained sockets=%zu timers=%zu\n", sockets, timers);
        std::printf(
            "attempted=%zu authenticated=%zu failed=%zu pong=%llu auth_ms=%llu max_auth_us=%llu\n",
            attempted_,
            online_,
            failures_,
            static_cast<unsigned long long>(pongs_),
            static_cast<unsigned long long>(
                authenticated_at_ == 0 ? 0 : authenticated_at_ - start_),
            static_cast<unsigned long long>(slowest_auth_us_));
        std::fflush(stdout);
        return healthy && sockets == 0 && timers == 0;
    }

private:

    /**
     * @brief Generate outbound IDs.
     * @return This client runner has no inbound sockets.
     */
    std::uint64_t NextId() noexcept override {
        return 0;
    }

    /**
     * @brief Open a bounded number of real connections per I/O turn.
     */
    void DialBatch() {
        loop_.Cancel(dial_timer_);
        for (std::size_t turn = 0; turn < 32 && attempted_ < slots_.size() && failures_ == 0;
             ++turn) {
            const auto id      = ++attempted_;
            const auto session = prefix_ + std::to_string(id);
            const auto port    = static_cast<std::uint16_t>(
                endpoint_.port_ + GetSessionShard(session, endpoint_.shards_));
            sockaddr_storage target{};
            if (!ParseAddress(endpoint_.host_.c_str(), port, target)) {
                throw std::invalid_argument("capacity runner requires a numeric IP address");
            }
            slots_[id - 1].started_ = uv_hrtime();
            if (const auto error =
                    transport_->Connect(id, reinterpret_cast<const sockaddr*>(&target))) {
                Failed(id, error);
            }
        }
        if (attempted_ < slots_.size() && failures_ == 0) {
            // Pace connection creation so the generator cannot overflow the OS accept backlog.
            dial_timer_ = loop_.After(10, [this] {
                dial_timer_ = Loop::no_timer_;
                DialBatch();
            });
        }
    }

    /**
     * @brief Authenticate an open native connection.
     * @param id Generation.
     * @param localPort Local socket port.
     * @param peerPort Server port.
     */
    void Connected(std::uint64_t id, std::uint16_t, std::uint16_t) override {
        if (const auto error =
                transport_->Send(id, EncodeAuth(prefix_ + std::to_string(id), token_, false))) {
            Failed(id, error);
        }
    }

    /**
     * @brief Track authentication and answer heartbeats.
     * @param id Generation.
     * @param bytes Borrowed stream input.
     */
    void Receive(std::uint64_t id, std::string_view bytes) override {
        auto&      slot    = slots_[id - 1];
        int        failure = 0;
        const auto error =
            slot.parser_.Feed(bytes, 1024, [&](Command command, std::string_view body) {
                if (command == Command::AUTH_OK && !slot.online_ && body.empty()) {
                    slot.online_ = true;
                    slowest_auth_us_ =
                        std::max(slowest_auth_us_, (uv_hrtime() - slot.started_) / 1000);
                    if (++online_ == slots_.size()) {
                        BeginHold();
                    }
                    return true;
                }
                if (command == Command::PING && slot.online_ && body.size() == kNumberSize) {
                    failure = transport_->Send(id, Encode(Command::PONG, body));
                    if (failure == 0) {
                        ++pongs_;
                    }
                } else if (
                    !CheckBroadcasts() || !slot.online_ || !VerifySample(slot, command, body)) {
                    failure = UV_EPROTO;
                }
                return failure == 0;
            });
        if (error || failure) {
            Failed(id, failure ? failure : UV_EPROTO);
        }
    }

    /**
     * @brief Check whether a local run has time for periodic broadcast verification.
     * @return True when the generator should validate application payloads.
     */
    bool CheckBroadcasts() const noexcept {
        return server_ && hold_ms_ >= 1000;
    }

    /**
     * @brief Start the hold after both sides have published their online counts.
     */
    void BeginHold() {
        if (server_ && server_->GetOnlineCount() != slots_.size()) {
            hold_timer_ = loop_.After(1, [this] {
                hold_timer_ = Loop::no_timer_;
                BeginHold();
            });
            return;
        }
        loop_.Cancel(formation_timer_);
        authenticated_at_ = loop_.Now();
        hold_timer_       = loop_.At(authenticated_at_ + hold_ms_, [this] {
            hold_timer_ = Loop::no_timer_;
            hold_ended_ = true;
            if (!CheckBroadcasts() || (samples_ >= 2 && CompleteSample())) {
                loop_.Halt();
            }
        });
        if (CheckBroadcasts()) {
            Broadcast();
        }
    }

    /**
     * @brief Verify one sequenced text or LZ4 broadcast delivery.
     */
    bool VerifySample(Slot& slot, Command command, std::string_view body) {
        const bool binary = (samples_ % 2) == 0;
        if (samples_ == 0 || slot.sample_ + 1 != samples_ ||
            command != (binary ? Command::BINARY_LZ4 : Command::TEXT)) {
            return false;
        }
        if (binary) {
            if (DecodeLz4(body, 1024, decoded_)) {
                return false;
            }
            body = decoded_;
        }
        if (body.size() < kNumberSize || GetNumber(body.data()) != samples_ ||
            body.substr(kNumberSize) != (binary ? kBinaryView : kText)) {
            return false;
        }
        slot.sample_ = samples_;
        ++verified_pushes_;
        if (CompleteSample()) {
            SampleDelivered();
        }
        return true;
    }

    bool CompleteSample() const noexcept {
        return verified_pushes_ == std::uint64_t(samples_) * slots_.size();
    }

    /**
     * @brief Schedule the next sample only after the current one reaches every client.
     */
    void SampleDelivered() {
        loop_.Cancel(sample_timer_);
        const auto now = loop_.Now();
        max_sample_delivery_ms_ = std::max(max_sample_delivery_ms_, now - sample_sent_);
        if (now - sample_sent_ >= kSampleTimeoutMs) {
            std::fprintf(stderr, "broadcast %u exceeded its delivery deadline\n", samples_);
            ++failures_;
            loop_.Halt();
            return;
        }
        if (hold_ended_ && samples_ >= 2) {
            loop_.Halt();
            return;
        }
        const auto interval = std::min<std::uint64_t>(hold_ms_ / 2, 10000);
        const auto next = std::max(now, sample_sent_ + interval);
        if (samples_ < 2 || next + interval / 2 <= authenticated_at_ + hold_ms_) {
            sample_timer_ = loop_.At(next, [this, next] {
                sample_timer_ = Loop::no_timer_;
                max_sample_timer_lateness_ms_ =
                    std::max(max_sample_timer_lateness_ms_, loop_.Now() - next);
                Broadcast();
            });
        }
    }

    /**
     * @brief Alternate verified broadcasts throughout the authenticated hold interval.
     */
    void Broadcast() {
        if (server_->GetOnlineCount() != slots_.size()) {
            std::fprintf(
                stderr, "online count changed before broadcast %u, server_online=%zu\n",
                samples_ + 1, server_->GetOnlineCount());
            ++failures_;
            loop_.Halt();
            return;
        }
        if (samples_ % 6 == 0) {
            Checkpoint();
        }
        const bool binary = (++samples_ % 2) == 0;
        sample_sent_      = loop_.Now();
        std::string payload(kNumberSize, '\0');
        PutNumber(payload.data(), samples_);
        payload.append(binary ? kBinaryView : kText);
        auto admission           = std::make_shared<std::promise<PushResult>>();
        sample_admission_        = admission->get_future();
        const PushHandler report = [admission](const PushResult& result) {
            admission->set_value(result);
        };
        const auto status = binary
                                ? server_->BroadcastBinary(
                                      std::as_bytes(std::span(payload)), Compression::LZ4, report)
                                : server_->BroadcastText(payload, Compression::NONE, report);
        if (status) {
            std::fprintf(stderr, "broadcast submission: %s\n", status.message().c_str());
            ++failures_;
            loop_.Halt();
            return;
        }
        sample_timer_ = loop_.At(sample_sent_ + kSampleTimeoutMs, [this] {
            sample_timer_ = Loop::no_timer_;
            std::fprintf(stderr, "broadcast %u exceeded its delivery deadline\n", samples_);
            ++failures_;
            loop_.Halt();
        });
    }

    /**
     * @brief Distinguish broadcast admission from delivery when a sample is incomplete.
     */
    void ReportSample() {
        if (sample_admission_.valid() &&
            sample_admission_.wait_for(0ms) == std::future_status::ready) {
            const auto result = sample_admission_.get();
            std::fprintf(
                stderr,
                "broadcast admission sample=%u targeted=%zu queued=%zu error=%s\n",
                samples_,
                result.targeted_,
                result.queued_,
                result.error_ ? result.error_.message().c_str() : "ok");
        }
        unsigned shown = 0;
        for (std::size_t index = 0; index < slots_.size() && shown < 8; ++index) {
            if (slots_[index].sample_ != samples_) {
                std::fprintf(
                    stderr,
                    "missing delivery connection=%zu sample=%u observed=%u\n",
                    index + 1,
                    samples_,
                    slots_[index].sample_);
                ++shown;
            }
        }
    }

    /**
     * @brief Count TCP and UDP handles still owned by the generator loop.
     */
    std::size_t SocketCount() noexcept {
        std::size_t count = 0;
        uv_walk(
            loop_.Native(),
            [](uv_handle_t* handle, void* value) {
                if (handle->type == UV_TCP || handle->type == UV_UDP) {
                    ++*static_cast<std::size_t*>(value);
                }
            },
            &count);
        return count;
    }

    /**
     * @brief Report live generator resources and whole-process resident memory.
     */
    void Checkpoint() {
        std::size_t rss       = 0;
        const int   rssStatus = uv_resident_set_memory(&rss);
        std::printf(
            "elapsed_ms=%llu server_online=%zu generator_sockets=%zu generator_timers=%zu "
            "rss_bytes=%zu rss_status=%d broadcast_deliveries=%llu max_sample_delivery_ms=%llu "
            "max_sample_timer_lateness_ms=%llu\n",
            static_cast<unsigned long long>(loop_.Now() - authenticated_at_),
            server_->GetOnlineCount(),
            SocketCount(),
            loop_.PendingTimers(),
            rss,
            rssStatus,
            static_cast<unsigned long long>(verified_pushes_),
            static_cast<unsigned long long>(max_sample_delivery_ms_),
            static_cast<unsigned long long>(max_sample_timer_lateness_ms_));
        std::fflush(stdout);
    }

    /**
     * @brief Record and stop on the first failed load connection.
     * @param id Generation.
     * @param status Native error.
     */
    void Failed(std::uint64_t id, int status) override {
        transport_->Close(id);
        if (++failures_ == 1) {
            std::fprintf(
                stderr,
                "connection %llu: %s\n",
                static_cast<unsigned long long>(id),
                UvError(status).message().c_str());
        }
        loop_.Halt();
    }

    /**
     * @brief Load parameters, per-connection parser state, I/O loop and measured counters.
     */
    Endpoint                   endpoint_;
    std::vector<Slot>          slots_;
    std::string                prefix_;
    std::string                token_;
    std::uint64_t              hold_ms_;
    Loop                       loop_;
    std::unique_ptr<Transport> transport_;
    Server*                    server_ = nullptr;
    std::string                decoded_;
    std::uint64_t              verified_pushes_              = 0;
    std::uint32_t              samples_                      = 0;
    std::uint64_t              sample_sent_                  = 0;
    std::uint64_t              max_sample_delivery_ms_       = 0;
    std::uint64_t              max_sample_timer_lateness_ms_ = 0;
    std::future<PushResult>    sample_admission_;
    std::size_t                attempted_        = 0;
    std::size_t                online_           = 0;
    std::size_t                failures_         = 0;
    std::uint64_t              pongs_            = 0;
    std::uint64_t              start_            = 0;
    std::uint64_t              authenticated_at_ = 0;
    std::uint64_t              slowest_auth_us_  = 0;
    Loop::TimerId              formation_timer_  = Loop::no_timer_;
    Loop::TimerId              dial_timer_       = Loop::no_timer_;
    Loop::TimerId              hold_timer_       = Loop::no_timer_;
    Loop::TimerId              sample_timer_     = Loop::no_timer_;
    bool                       timeout_          = false;
    bool                       hold_ended_       = false;
};

/**
 * @brief Parse a positive integer.
 * @param value Argument text.
 * @return Parsed value.
 */
std::uint64_t Number(std::string_view value) {
    std::uint64_t result = 0;
    const auto    parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || result == 0) {
        throw std::invalid_argument("expected a positive integer");
    }
    return result;
}

/**
 * @brief Run a server and load generator against actual local sockets.
 * @param protocol Transport.
 * @param count Number of clients.
 * @param holdMs Duration.
 * @param shards Number of independent local listener ports.
 * @param cycles Number of complete connection generations to exercise.
 * @return True on success.
 */
bool Loopback(
    TransportProtocol protocol,
    std::size_t       count,
    std::uint64_t     holdMs,
    std::uint16_t     shards,
    std::size_t       cycles) {
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        std::mutex              mutex;
        std::condition_variable changed;
        std::size_t             listeners = 0;
        std::uint16_t           port      = 0;
        std::error_code         listenError;
        std::uint64_t           opened = 0, closed = 0;
        std::uint64_t           authTimeouts = 0, heartbeatTimeouts = 0, otherFailures = 0;
        auto                    options = ServerOptions{};
        options.max_connections_        = 10000000;
        options.transport_              = protocol;
        if (cycles > 1 || holdMs < 60000) {
            options.ping_interval_ = 1s;
        }
        if (cycles > 1) {
            options.pong_timeout_ = 2s;
        }
        options.endpoint_.shards_       = shards;
        if (shards > 1) {
            options.endpoint_.port_ = static_cast<std::uint16_t>(20000 + uv_hrtime() % 10000);
        }
        const EventHandler observe = [&](const Event& event) {
            switch (event.kind_) {
            case Event::Kind::LISTENING: {
                const std::lock_guard lock(mutex);
                ++listeners;
                if (event.shard_ == 0) {
                    port = event.local_port_;
                }
                changed.notify_one();
                break;
            }
            case Event::Kind::FAILURE: {
                const std::lock_guard lock(mutex);
                listenError = event.error_;
                changed.notify_one();
                break;
            }
            case Event::Kind::CONNECTED: {
                const std::lock_guard lock(mutex);
                ++opened;
                break;
            }
            case Event::Kind::DISCONNECTED: {
                const std::lock_guard lock(mutex);
                ++closed;
                if (event.error_ == MakeError(Error::AUTH_TIMEOUT)) {
                    ++authTimeouts;
                } else if (event.error_ == MakeError(Error::HEARTBEAT_TIMEOUT)) {
                    ++heartbeatTimeouts;
                } else if (
                    event.error_ && event.error_ != MakeError(Error::PEER_CLOSED) &&
                    event.error_ != std::errc::connection_reset) {
                    if (++otherFailures == 1) {
                        std::fprintf(
                            stderr,
                            "first server disconnect: %s\n",
                            event.error_.message().c_str());
                    }
                }
                changed.notify_one();
                break;
            }
            default: break;
            }
        };
        std::unique_ptr<Server> server;
        const auto              start = [&]() -> std::error_code {
            listeners = 0;
            port      = 0;
            listenError.clear();
            server = std::make_unique<Server>(options, observe);
            if (const auto error = server->SetPassphrase("capacity-test")) {
                return error;
            }
            if (const auto error = server->Start()) {
                return error;
            }
            std::unique_lock lock(mutex);
            if (!changed.wait_for(lock, 5s, [&] { return listeners == shards || listenError; })) {
                return std::make_error_code(std::errc::timed_out);
            }
            return listenError;
        };
        if (const auto error = start()) {
            if (error == std::errc::address_in_use && shards > 1) {
                continue;
            }
            std::fprintf(stderr, "listener startup: %s\n", error.message().c_str());
            return false;
        }
        std::printf(
            "hold_ms=%llu ping_ms=%lld pong_timeout_ms=%lld cycles=%zu\n",
            static_cast<unsigned long long>(holdMs),
            static_cast<long long>(options.ping_interval_.count()),
            static_cast<long long>(options.pong_timeout_.count()), cycles);
        std::fflush(stdout);
        for (std::size_t cycle = 1; cycle <= cycles; ++cycle) {
            {
                Generator generator(
                    protocol,
                    {"127.0.0.1", port, shards},
                    count,
                    "loopback-",
                    "capacity-test",
                    holdMs);
                if (!generator.Run(server.get())) {
                    const std::lock_guard lock(mutex);
                    std::fprintf(
                        stderr,
                        "hold failed: server_auth_timeouts=%llu server_heartbeat_timeouts="
                        "%llu server_other_failures=%llu\n",
                        static_cast<unsigned long long>(authTimeouts),
                        static_cast<unsigned long long>(heartbeatTimeouts),
                        static_cast<unsigned long long>(otherFailures));
                    return false;
                }
            }
            const auto draining = std::chrono::steady_clock::now();
            {
                std::unique_lock lock(mutex);
                const auto       expected = std::uint64_t(cycle) * count;
                const bool collected = changed.wait_for(
                    lock, options.ping_interval_ + options.pong_timeout_ + 3s, [&] {
                        return listenError || (closed >= expected && server->GetOnlineCount() == 0);
                    });
                const auto online         = server->GetOnlineCount();
                const auto elapsed        = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - draining);
                const auto expectedHeartbeats = protocol == TransportProtocol::KCP ? expected : 0;
                std::printf(
                    "cycle=%zu shards=%u server_opened=%llu server_closed=%llu server_online=%zu "
                    "server_auth_timeouts=%llu server_heartbeat_timeouts=%llu "
                    "server_other_failures=%llu collection_ms=%lld\n",
                    cycle,
                    static_cast<unsigned>(shards),
                    static_cast<unsigned long long>(opened),
                    static_cast<unsigned long long>(closed),
                    online,
                    static_cast<unsigned long long>(authTimeouts),
                    static_cast<unsigned long long>(heartbeatTimeouts),
                    static_cast<unsigned long long>(otherFailures),
                    static_cast<long long>(elapsed.count()));
                std::fflush(stdout);
                if (!collected || listenError || opened != expected || closed != expected ||
                    online != 0 || authTimeouts != 0 || heartbeatTimeouts != expectedHeartbeats ||
                    otherFailures != 0) {
                    return false;
                }
            }
            if (cycles >= 3 && cycle == cycles - 1) {
                options.endpoint_.port_ = port;
                server.reset();
                if (const auto error = start()) {
                    std::fprintf(stderr, "listener restart: %s\n", error.message().c_str());
                    return false;
                }
                std::printf("listener_restarted port=%u\n", static_cast<unsigned>(port));
            }
        }
        return true;
    }
    std::fputs("no contiguous listener ports available\n", stderr);
    return false;
}

}  // namespace

/**
 * @brief Launch a local test or a distributed load runner.
 * @param argc Argument count.
 * @param argv Arguments.
 * @return Process status.
 */
int main(int argc, char** argv) {
    try {
        if (argc < 4) {
            throw std::invalid_argument("missing arguments");
        }
        const std::string_view kind = argv[1];
        if (kind != "tcp" && kind != "kcp") {
            throw std::invalid_argument("transport must be tcp or kcp");
        }
        const auto protocol = kind == "tcp" ? TransportProtocol::TCP : TransportProtocol::KCP;
        const auto count    = Number(argv[2]);
        const auto holdMs   = Number(argv[3]);
        if (count > std::numeric_limits<std::size_t>::max() || holdMs > 86400000) {
            throw std::invalid_argument("connection count or duration is out of range");
        }
        if (argc >= 4 && argc <= 6) {
            const auto shards = argc >= 5 ? Number(argv[4]) : 1;
            const auto cycles = argc == 6 ? Number(argv[5]) : 1;
            if (shards > 256 || cycles > 10000 || count > 10000000) {
                throw std::invalid_argument("loopback count, shard count or cycles are out of range");
            }
            return Loopback(protocol, static_cast<std::size_t>(count), holdMs,
                            static_cast<std::uint16_t>(shards), static_cast<std::size_t>(cycles))
                       ? 0 : 1;
        }
        if (argc != 9 || Number(argv[5]) > 65535 || Number(argv[6]) > 256 ||
            Number(argv[5]) + Number(argv[6]) - 1 > 65535) {
            throw std::invalid_argument("invalid remote parameters");
        }
        Endpoint target{
            argv[4],
            static_cast<std::uint16_t>(Number(argv[5])),
            static_cast<std::uint16_t>(Number(argv[6]))};
        Generator generator(protocol, target, count, argv[7], argv[8], holdMs);
        return generator.Run() ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(
            stderr,
            "%s\nusage: comet_capacity tcp|kcp connections hold-ms "
            "[shards [cycles] | ip base-port shards session-prefix passphrase]\n",
            error.what());
        return 1;
    }
}

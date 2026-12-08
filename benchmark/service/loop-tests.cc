/**
 * @file loop-tests.cc
 * @brief Exercises event-loop recovery with deterministic transport completions.
 */

#include "protocol-tests.h"

#include "../../components/service/backend/backend.h"

#include <deque>
#include <thread>
#include <unordered_set>

namespace XOS::Service::Tests {
namespace {

using namespace std::chrono_literals;
using Detail::IoEvent;

/**
 * @brief Supplies native-style transport completion and startup results to the event loop.
 */
class ScriptedBackend final : public Detail::Backend {
public:

    std::error_code Bind(
        const Endpoint& endpoint,
        bool            datagram,
        std::uintptr_t& id,
        std::uint16_t&  port) override {
        if (datagram && udp_bind_error_) {
            return std::exchange(udp_bind_error_, {});
        }
        id   = ++generation_;
        port = endpoint.port_ == 0 ? static_cast<std::uint16_t>(id) : endpoint.port_;
        bound_.insert(id);
        return {};
    }

    std::error_code Read(std::uintptr_t id) override {
        reads_.push_back(id);
        return std::exchange(read_error_, {});
    }

    std::error_code Write(std::uintptr_t id, std::string&& bytes) override {
        writes_.emplace_back(id, std::move(bytes));
        return std::exchange(write_error_, {});
    }

    std::error_code Wait(int timeout, IoEvent& event) override {
        wait_ = timeout;
        if (!events_.empty()) {
            event = std::move(events_.front());
            events_.pop_front();
        }
        return std::exchange(wait_error_, {});
    }

    void Wake() noexcept override {
        ++wakes_;
    }

    void Close(std::uintptr_t id) noexcept override {
        bound_.erase(id);
    }

    std::deque<IoEvent>                                 events_;
    std::unordered_set<std::uintptr_t>                  bound_;
    std::vector<std::uintptr_t>                         reads_;
    std::vector<std::pair<std::uintptr_t, std::string>> writes_;
    std::error_code                                     udp_bind_error_;
    std::error_code                                     read_error_;
    std::error_code                                     write_error_;
    std::error_code                                     wait_error_;
    std::uintptr_t                                      generation_ = 100;
    int                                                 wait_       = -1;
    unsigned                                            wakes_      = 0;
};

ScriptedBackend* transport = nullptr;
std::error_code  startError;
std::error_code  startupWaitError;

std::error_code Error(std::errc code) {
    return std::make_error_code(code);
}

void TestBackendStartup() {
    startError = Error(std::errc::too_many_files_open);
    EventLoop loop;
    Check(!loop.IsSupported() && !loop.Supports(Protocol::HTTP), "backend failed to initialize");
    Check(
        loop.ListenHttp({}, [](const HttpRequest&) { return HttpResponse{}; }).error_ == startError,
        "listen returns the startup error");
    Check(
        loop.Poll() == startError && loop.Run() == startError,
        "startup error reaches poll and run");
    loop.Stop();
    startError.clear();
    startupWaitError = Error(std::errc::io_error);
    Check(
        ServeHttp({}, [](const HttpRequest&) { return HttpResponse{}; }) == startupWaitError,
        "ServeHttp returns the loop failure after a successful listen");
    startupWaitError.clear();
}

void TestTcpRecovery() {
    EventLoop                                               loop;
    constexpr std::uintptr_t                                kClient = 900;
    std::vector<std::pair<std::uintptr_t, std::error_code>> errors;
    Check(
        !loop.SetErrorHandler([&](std::uintptr_t id, std::error_code code) {
            errors.emplace_back(id, code);
            throw 0;
        }),
        "install error observer");
    const auto handler = [&](const HttpRequest&) {
        const auto busy = Error(std::errc::device_or_resource_busy);
        Check(loop.Poll() == busy && loop.Run() == busy, "prevent nested dispatch");
        Check(loop.SetErrorHandler({}) == busy, "prevent mutation from the handler");
        Check(
            loop.ListenNtp({}).error_ == busy && !loop.Close(kClient), "prevent listener mutation");
        return HttpResponse::Text("ok");
    };

    const auto readError   = Error(std::errc::not_enough_memory);
    transport->read_error_ = readError;
    Check(loop.ListenHttp({}, handler).error_ == readError, "report initial read failure");
    Check(transport->bound_.empty(), "failed listener endpoint is closed");
    const auto listening = loop.ListenHttp({}, handler);
    Check(static_cast<bool>(listening), "open test listener");

    transport->events_.push_back({
        .kind_     = IoEvent::Kind::ACCEPT,
        .socket_   = listening.id_,
        .accepted_ = kClient,
    });
    transport->bound_.insert(kClient);
    transport->events_.push_back({
        .kind_   = IoEvent::Kind::READ,
        .socket_ = kClient,
        .data_   = "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n",
    });
    Check(!loop.Poll(), "dispatch accepted HTTP request");
    Check(
        transport->writes_.size() == 1 && transport->writes_.back().first == kClient &&
            transport->writes_.back().second.ends_with("\r\n\r\nok"),
        "queue the full response");
    transport->events_.push_back({
        .kind_   = IoEvent::Kind::WRITE_PROGRESS,
        .socket_ = kClient,
    });
    Check(!loop.Poll() && transport->bound_.contains(kClient), "retain partial write");
    transport->events_.push_back({.kind_ = IoEvent::Kind::WRITE, .socket_ = kClient});
    Check(!loop.Poll() && !transport->bound_.contains(kClient), "retire complete HTTP session");

    const auto refused = Error(std::errc::connection_aborted);
    transport->events_.push_back({
        .kind_   = IoEvent::Kind::ACCEPT,
        .socket_ = listening.id_,
        .error_  = refused,
    });
    Check(
        !loop.Poll() && errors.size() == 1 && errors.back() == std::pair{listening.id_, refused},
        "report failed accept even when observer throws");
    const auto queueError  = Error(std::errc::io_error);
    transport->wait_error_ = queueError;
    Check(
        loop.Poll(-1ms) == queueError && transport->wait_ == 0,
        "report queue failure and clamp wait");
    loop.Stop();
    Check(transport->wakes_ == 1 && !loop.Run(), "stop requests a native wake");
    Check(loop.Close(listening.id_) && transport->bound_.empty(), "retire listener after failure");
}

void TestUdpRecovery() {
    EventLoop loop;
    transport->udp_bind_error_ = Error(std::errc::address_in_use);
    const auto listener        = loop.ListenDns({}, [](const DnsQuestion&) {
        DnsReply response;
        response.AddA({127, 0, 0, 1});
        return response;
    });
    Check(
        static_cast<bool>(listener) && listener.id_ == 102 && transport->bound_.size() == 2,
        "retry DNS ephemeral TCP/UDP collision");
    const auto udp      = transport->generation_;
    const auto udpError = Error(std::errc::io_error);
    unsigned   errors   = 0;
    Check(
        !loop.SetErrorHandler([&](std::uintptr_t id, std::error_code code) {
            Check(id == listener.id_ && code == udpError, "UDP errors use the public listener ID");
            ++errors;
        }),
        "install UDP observer");

    transport->events_.push_back({
        .kind_   = IoEvent::Kind::READ,
        .socket_ = udp,
        .error_  = udpError,
    });
    const auto reads = transport->reads_.size();
    Check(
        !loop.Poll() && errors == 1 && transport->reads_.size() == reads,
        "delay failed UDP read instead of spinning");
    std::this_thread::sleep_for(300ms);
    Check(
        !loop.Poll() && transport->reads_.size() == reads + 1 && transport->reads_.back() == udp,
        "retry the affected UDP socket");

    std::string question(12, '\0');
    question[5] = 1;
    question.append("\0\0\x01\0\x01", 5);
    transport->events_.push_back({
        .kind_   = IoEvent::Kind::READ,
        .socket_ = udp,
        .data_   = question,
    });
    transport->events_.push_back({
        .kind_   = IoEvent::Kind::WRITE,
        .socket_ = udp,
        .error_  = udpError,
    });
    Check(
        !loop.Poll() && errors == 2 && transport->writes_.size() == 1 &&
            transport->reads_.size() == reads + 2 && transport->reads_.back() == udp,
        "receive and rearm after an asynchronous UDP write failure");
    Check(loop.Close(listener.id_) && transport->bound_.empty(), "close both sockets on retry");
}

}  // namespace
}  // namespace XOS::Service::Tests

namespace XOS::Service::Detail {

std::unique_ptr<Backend> CreateBackend() {
    if (Tests::startError) {
        throw std::system_error(Tests::startError);
    }
    auto result         = std::make_unique<Tests::ScriptedBackend>();
    result->wait_error_ = Tests::startupWaitError;
    Tests::transport    = result.get();
    return result;
}

}  // namespace XOS::Service::Detail

int main() {
    XOS::Service::Tests::TestBackendStartup();
    XOS::Service::Tests::TestTcpRecovery();
    XOS::Service::Tests::TestUdpRecovery();
}

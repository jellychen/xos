/**
 * @file transport-test.cc
 * @brief Checks synchronous and asynchronous file, MQTT and UDP protocol clients.
 */

#include "async-callback-test.h"
#include "../../../components/net/core/error.h"
#include "../../../components/net/core/datagram.h"
#include "../../../components/net/core/io-task.h"
#include "../../../components/net/core/io-wait.h"
#include "../../../components/net/protocol/dhcp/client.h"
#include "../../../components/net/protocol/file-transfer/client.h"
#include "../../../components/net/protocol/mqtt/client.h"
#include "../../../components/net/protocol/ntp/client.h"
#include "../../../components/net/protocol/snmp/client.h"

#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/socket.h>
#endif

#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
#endif

namespace Net {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Stop a test when the expected result is false.
 * @param condition Assertion result.
 * @param message Failure diagnostic.
 */
void Expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify that a synchronous call or future reports the required failure.
 * @param operation Operation expected to throw.
 * @param expected Required Net error category.
 */
template <typename Operation>
void ExpectError(Operation operation, ErrorKind expected) {
    try {
        operation();
    } catch (const Error& error) {
        Expect(error.Kind() == expected, error.what());
        return;
    }
    throw std::runtime_error("transport operation unexpectedly succeeded");
}

/**
 * @brief Bound the test's wait and verify the asynchronous failure category.
 * @param pending Future expected to fail promptly.
 * @param expected Required Net error category.
 */
template <typename Result>
void ExpectPendingError(std::future<Result>& pending, ErrorKind expected) {
    Expect(pending.wait_for(3s) == std::future_status::ready, "transport future missed deadline");
    ExpectError([&] { static_cast<void>(pending.get()); }, expected);
}

/**
 * @brief Verify FTP download, upload and list through synchronous and asynchronous methods.
 * @param port FTP fixture port text.
 * @param caFile Optional CA file for implicit or explicit TLS.
 * @param upgrade True for TLS negotiated with AUTH on the FTP control channel.
 */
void TestFtp(const char* port, const std::filesystem::path& caFile = {}, bool upgrade = false) {
    const auto scheme = caFile.empty() || upgrade ? "ftp://" : "ftps://";
    const auto host   = caFile.empty() ? "127.0.0.1" : "localhost";
    const auto base   = std::string(scheme) + host + ":" + port + "/";
    const TransferOptions options{
        .username_    = "fixture",
        .password_    = "password",
        .ca_file_     = caFile,
        .require_tls_ = !caFile.empty()};
    const FileTransferClient files(options);
    const std::string        data("binary\0data", 11);
    Expect(files.Download(base + "sample") == data, "FTP download changed file data");
    Expect(files.DownloadAsync(base + "sample").get() == data, "background FTP download failed");
    Expect(TestSupport::CallbackResult<std::string>([&](auto callback) {
               return files.DownloadWithCallback(base + "sample", std::move(callback));
           }) == data, "FTP callback changed binary data");
    files.Upload(base + "sync", data);
    files.UploadAsync(base + "async", data).get();
    Expect(files.List(base).find("sync") != std::string::npos, "FTP names-only listing failed");
    Expect(
        files.ListAsync(base).get().find("async") != std::string::npos,
        "background FTP listing failed");
    Expect(files.Download(base + "async") == data, "FTP upload changed binary data");
    ExpectError([&] { static_cast<void>(files.Download(base + "missing")); }, ErrorKind::TRANSPORT);
    auto limited       = options;
    limited.max_bytes_ = 4;
    auto oversized     = FileTransferClient(limited).DownloadAsync(base + "sample");
    ExpectPendingError(oversized, ErrorKind::RESPONSE_TOO_LARGE);
    auto timed     = options;
    timed.timeout_ = 200ms;
    auto stalled   = FileTransferClient(timed).DownloadAsync(base + "stall");
    ExpectPendingError(stalled, ErrorKind::TIMEOUT);
    Net::StopSource stop;
    auto             stopped = files.DownloadAsync(base + "stall", stop.get_token());
    Expect(stopped.wait_for(60ms) == std::future_status::timeout, "FTP stall ended prematurely");
    stop.request_stop();
    ExpectPendingError(stopped, ErrorKind::CANCELLED);
    if (caFile.empty()) {
        auto protectedOptions         = options;
        protectedOptions.require_tls_ = true;
        ExpectError(
            [&] { static_cast<void>(FileTransferClient(protectedOptions).List(base)); },
            ErrorKind::TRANSPORT);
    } else {
        const auto wrongHost = std::string(scheme) + "127.0.0.1:" + port + "/sample";
        ExpectError([&] { static_cast<void>(files.Download(wrongHost)); }, ErrorKind::TRANSPORT);
    }
    Expect(files.Download(base + "sample") == data, "FTP did not recover after failures");
}

/**
 * @brief Occupy a reactor admission slot without opening a socket.
 * @return Suspended operation released by its stop token.
 */
Detail::IoTask<void> HoldShard() {
    co_await Detail::AwaitTime(Detail::IoState::Clock::time_point::max());
    co_return std::monostate{};
}

/**
 * @brief Verify a full affinity shard cannot reject operations that can run elsewhere.
 * @param ntpPort Healthy NTP fixture.
 */
void TestShardSaturation(std::uint16_t ntpPort) {
    Net::StopSource               stop;
    std::vector<std::future<void>> pinned;
    const auto deadline = Detail::Deadline(8s);
    try {
        for (int index = 0; index < 1024; ++index) {
            pinned.push_back(
                HoldShard().Start(deadline, stop.get_token(), Detail::IoAffinity::SINGLE_SHARD));
        }
        ExpectError(
            [&] {
                static_cast<void>(
                    HoldShard().Start(deadline, stop.get_token(), Detail::IoAffinity::SINGLE_SHARD));
            },
            ErrorKind::BACKPRESSURE);
        for (int probe = 0; probe < 8; ++probe) {
            Expect(
                NtpClient::Query("127.0.0.1", ntpPort).stratum_ == 2,
                "an occupied affinity shard blocked another protocol");
        }
    } catch (...) {
        stop.request_stop();
        throw;
    }
    stop.request_stop();
    for (auto& operation : pinned) {
        ExpectPendingError(operation, ErrorKind::CANCELLED);
    }
}

/**
 * @brief Verify MQTT QoS 0 binary messages through synchronous and asynchronous methods.
 * @param port MQTT fixture port text.
 * @param caFile Optional CA file for the TLS fixture.
 */
void TestMqtt(const char* port, const std::filesystem::path& caFile = {}) {
    const auto            base  = (caFile.empty() ? "mqtt://127.0.0.1:" : "mqtts://localhost:") +
                                  std::string(port) + "/fixture/";
    const auto            topic = base + "data";
    const TransferOptions options{.ca_file_ = caFile, .require_tls_ = !caFile.empty()};
    const MqttClient      mqtt(options);
    const auto            payload = std::string("a\0", 2) + std::string(5000, 'b');
    mqtt.Publish(topic, payload);
    mqtt.PublishAsync(topic, payload).get();
    TestSupport::CallbackResult<void>([&](auto callback) {
        return mqtt.PublishWithCallback(topic, payload, std::move(callback));
    });
    Expect(TestSupport::CallbackResult<MqttMessage>([&](auto callback) {
               return mqtt.ReceiveWithCallback(topic, std::move(callback));
           }).payload_ == payload, "MQTT callback changed publication data");
    const auto received = mqtt.Receive(topic);
    Expect(
        received.topic_ == "fixture/data" && received.payload_ == payload,
        "MQTT receive changed a split publication");
    const auto async = mqtt.ReceiveAsync(topic).get();
    Expect(
        async.topic_ == received.topic_ && async.payload_ == payload,
        "background MQTT receive failed");
    ExpectError([&] { static_cast<void>(mqtt.Receive(base + "other")); }, ErrorKind::TRANSPORT);
    Expect(
        mqtt.Receive(base + "../branch").topic_ == "fixture/../branch",
        "MQTT URL resolution changed a literal dot level");
    Expect(mqtt.Receive(base + "%23").topic_ == "fixture", "MQTT # did not match the parent topic");
    Expect(
        mqtt.Receive(base + "%2B/data").topic_ == "fixture//data",
        "MQTT + did not match an empty topic level");
    bool invalidPublish = false;
    try {
        mqtt.PublishAsync(base + "%2B", payload).get();
    } catch (const std::invalid_argument&) {
        invalidPublish = true;
    }
    Expect(invalidPublish, "MQTT published with a wildcard topic");
    ExpectError([&] { static_cast<void>(mqtt.Receive(base + "truncated")); }, ErrorKind::TRANSPORT);
    auto limited       = options;
    limited.max_bytes_ = 128;
    auto oversized     = MqttClient(limited).ReceiveAsync(topic);
    ExpectPendingError(oversized, ErrorKind::RESPONSE_TOO_LARGE);
    auto timed     = options;
    timed.timeout_ = 200ms;
    auto stalled   = MqttClient(timed).ReceiveAsync(base + "stall");
    ExpectPendingError(stalled, ErrorKind::TIMEOUT);
    Net::StopSource stop;
    auto             stopped = mqtt.ReceiveAsync(base + "stall", stop.get_token());
    Expect(stopped.wait_for(60ms) == std::future_status::timeout, "MQTT stall ended prematurely");
    stop.request_stop();
    ExpectPendingError(stopped, ErrorKind::CANCELLED);
    if (!caFile.empty()) {
        const auto wrongHost = "mqtts://127.0.0.1:" + std::string(port) + "/fixture/data";
        ExpectError([&] { static_cast<void>(mqtt.Receive(wrongHost)); }, ErrorKind::TRANSPORT);
    }
    Expect(mqtt.Receive(topic).payload_ == payload, "MQTT did not recover after failures");
}

/**
 * @brief Read the local port selected for a fixture connection.
 * @param socket Borrowed IPv4 or IPv6 socket.
 * @return Local port in host byte order.
 */
std::uint16_t BoundPort(const Detail::Datagram& socket) {
    sockaddr_storage address{};
#ifdef _WIN32
    int size = sizeof(address);
#else
    socklen_t size = sizeof(address);
#endif
    Expect(getsockname(socket.Handle(), reinterpret_cast<sockaddr*>(&address), &size) == 0,
           "Cannot read UDP test socket address");
    return ntohs(address.ss_family == AF_INET6
                     ? reinterpret_cast<const sockaddr_in6*>(&address)->sin6_port
                     : reinterpret_cast<const sockaddr_in*>(&address)->sin_port);
}

/**
 * @brief Verify the native bind failure and reuse of a port after its owner closes.
 * @param host Numeric loopback address for the chosen address family.
 * @param remotePort Port of an available fixture.
 */
void TestDatagramBind(std::string_view host, std::uint16_t remotePort) {
    std::uint16_t localPort;
    {
        const Detail::Datagram owner(host, remotePort);
        localPort = BoundPort(owner);
        Expect(localPort != 0, "The connected UDP socket has no local port");
        try {
            Detail::Datagram conflicting(host, remotePort, localPort);
            throw std::runtime_error("UDP bound an already occupied port");
        } catch (const Error& error) {
#ifdef _WIN32
            constexpr int occupied = WSAEADDRINUSE;
#else
            constexpr int occupied = EADDRINUSE;
#endif
            const std::string_view message(error.what());
            const auto detail = message.find("): ");
            Expect(error.Kind() == ErrorKind::TRANSPORT && message.starts_with("UDP bind failed (") &&
                       detail != message.npos && detail + 3 < message.size(),
                   "UDP bind failure lost its native diagnostic");
            Expect(error.SystemCode() == std::error_code(occupied, std::system_category()) &&
                       error.CurlCode() == 0,
                   "UDP bind failure lost its native error code");
        }
    }
    const Detail::Datagram rebound(host, remotePort, localPort);
    Expect(BoundPort(rebound) == localPort, "UDP did not bind the released local port");
}

/**
 * @brief Verify both API modes for all UDP protocols.
 * @param ntpPort Fixture NTP port.
 * @param dhcpPort Fixture DHCP server port.
 * @param snmpPort Fixture SNMP agent port.
 * @param quietPort Fixture UDP port that drops every request.
 * @param unsyncedPort Fixture NTP port returning a stratum-zero reply.
 */
void TestUdp(
    std::uint16_t ntpPort,
    std::uint16_t dhcpPort,
    std::uint16_t snmpPort,
    std::uint16_t quietPort,
    std::uint16_t unsyncedPort) {
    constexpr std::string_view host = "127.0.0.1";
    TestDatagramBind(host, ntpPort);
    const auto                 ntp  = NtpClient::Query(host, ntpPort);
    Expect(ntp.stratum_ == 2 && ntp.offset_ > -1s && ntp.offset_ < 1s, "NTP sample was invalid");
    Expect(NtpClient::QueryAsync(host, ntpPort).get().stratum_ == 2, "background NTP query failed");
    Expect(TestSupport::CallbackResult<NtpSample>([&](auto callback) {
               return NtpClient::QueryWithCallback(host, std::move(callback), ntpPort);
           }).stratum_ == 2, "NTP callback returned an invalid sample");
    TestSupport::CallbackError<NtpSample>([&](auto callback) {
        return NtpClient::QueryWithCallback(host, std::move(callback), quietPort, 35ms);
    }, ErrorKind::TIMEOUT);
    Net::StopSource callbackStop;
    callbackStop.request_stop();
    TestSupport::CallbackError<NtpSample>([&](auto callback) {
        return NtpClient::QueryWithCallback(
            host, std::move(callback), ntpPort, 2s, callbackStop.get_token());
    }, ErrorKind::CANCELLED);
    ExpectError(
        [&] { static_cast<void>(NtpClient::Query(host, unsyncedPort)); }, ErrorKind::TRANSPORT);

    constexpr DhcpClient::HardwareAddress mac{2, 1, 2, 3, 4, 5};
    const auto offer = DhcpClient::Request(mac, false, host, dhcpPort, 0);
    Expect(TestSupport::CallbackResult<DhcpLease>([&](auto callback) {
               return DhcpClient::RequestWithCallback(mac, false, std::move(callback), host, dhcpPort, 0);
           }).address_ == offer.address_, "DHCP callback returned a different offer");
    Expect(
        offer.address_ == "192.0.2.20" && offer.server_ == "192.0.2.1", "DHCP offer was invalid");
    const auto lease = DhcpClient::RequestAsync(mac, true, host, dhcpPort, 0).get();
    Expect(
        lease.address_ == offer.address_ && lease.lifetime_seconds_ == 3600 &&
            lease.dns_servers_.size() == 1 && lease.dns_servers_.front() == "8.8.8.8",
        "DHCP acknowledged lease was invalid");
    constexpr DhcpClient::HardwareAddress lossMac{2, 1, 2, 3, 4, 6};
    Expect(
        DhcpClient::RequestAsync(lossMac, true, host, dhcpPort, 0, 12s).get().address_ ==
            offer.address_,
        "DHCP did not recover the dropped DISCOVER and REQUEST");
    constexpr DhcpClient::HardwareAddress deniedMac{2, 1, 2, 3, 4, 7};
    ExpectError(
        [&] { static_cast<void>(DhcpClient::Request(deniedMac, true, host, dhcpPort, 0)); },
        ErrorKind::TRANSPORT);

    constexpr std::string_view oid   = ".1.3.6.1.2.1.1.1.0";
    const auto                 value = SnmpClient::Get(host, "fixture", oid, snmpPort);
    Expect(TestSupport::CallbackResult<SnmpValue>([&](auto callback) {
               return SnmpClient::GetWithCallback(host, "fixture", oid, std::move(callback), snmpPort);
           }).bytes_ == value.bytes_, "SNMP callback changed varbind data");
    Expect(
        value.tag_ == 4 && value.bytes_ == "Net SNMP fixture", "SNMP response varbind was wrong");
    Expect(
        SnmpClient::GetAsync(host, "fixture", oid, snmpPort).get().bytes_ == value.bytes_,
        "background SNMP GET failed");
    auto agentError = SnmpClient::GetAsync(host, "fixture", ".1.3.6.1.2.1.1.1.1", snmpPort);
    ExpectPendingError(agentError, ErrorKind::TRANSPORT);
    constexpr std::string_view retryOid = ".1.3.6.1.2.1.1.1.2";
    auto shortSnmp = SnmpClient::GetAsync(host, "fixture", retryOid, snmpPort, 100ms);
    auto retrySnmp = SnmpClient::GetAsync(host, "fixture", retryOid, snmpPort, 1200ms);
    ExpectPendingError(shortSnmp, ErrorKind::TIMEOUT);
    Expect(retrySnmp.get().bytes_ == value.bytes_, "SNMP did not recover a dropped GET");

    auto silentDhcp = DhcpClient::RequestAsync(mac, true, host, quietPort, 0, 100ms);
    auto silentSnmp = SnmpClient::GetAsync(host, "fixture", oid, quietPort, 100ms);
    ExpectPendingError(silentDhcp, ErrorKind::TIMEOUT);
    ExpectPendingError(silentSnmp, ErrorKind::TIMEOUT);
    Net::StopSource stop;
    auto             stoppedDhcp =
        DhcpClient::RequestAsync(mac, true, host, quietPort, 0, 3s, stop.get_token());
    auto stoppedSnmp = SnmpClient::GetAsync(host, "fixture", oid, quietPort, 3s, stop.get_token());
    Expect(
        stoppedDhcp.wait_for(30ms) == std::future_status::timeout &&
            stoppedSnmp.wait_for(30ms) == std::future_status::timeout,
        "silent DHCP or SNMP request finished early");
    stop.request_stop();
    ExpectPendingError(stoppedDhcp, ErrorKind::CANCELLED);
    ExpectPendingError(stoppedSnmp, ErrorKind::CANCELLED);
}

/**
 * @brief Check IPv6 loopback for each UDP client that accepts IPv6 peers.
 * @param ntpPort IPv6 NTP fixture port, or zero when IPv6 is unavailable.
 * @param snmpPort IPv6 SNMP fixture port, or zero when IPv6 is unavailable.
 */
void TestIpv6(std::uint16_t ntpPort, std::uint16_t snmpPort) {
    if (ntpPort == 0 || snmpPort == 0) {
        return;
    }
    constexpr std::string_view host = "::1";
    TestDatagramBind(host, ntpPort);
    constexpr std::string_view oid  = "1.3.6.1.2.1.1.1.0";
    auto                       ntp  = NtpClient::QueryAsync(host, ntpPort, 2s);
    auto                       snmp = SnmpClient::GetAsync(host, "fixture", oid, snmpPort, 2s);
    Expect(ntp.get().stratum_ == 2, "IPv6 NTP query failed");
    Expect(snmp.get().bytes_ == "Net SNMP fixture", "IPv6 SNMP GET failed");
}

#ifdef __APPLE__
/**
 * @brief Sample descriptors and live thread counts from the kernel.
 * @return Number of open descriptors and threads, respectively.
 */
std::pair<int, int> Resources() {
    const auto               pid = getpid();
    std::vector<proc_fdinfo> descriptors(8192);
    const auto               limit = static_cast<int>(descriptors.size() * sizeof(proc_fdinfo));
    const auto    used = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, descriptors.data(), limit);
    proc_taskinfo task{};
    Expect(used > 0 && used < limit, "could not count protocol file descriptors");
    Expect(
        proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &task, sizeof(task)) == sizeof(task),
        "could not count protocol worker threads");
    return {used / static_cast<int>(sizeof(proc_fdinfo)), task.pti_threadnum};
}
#endif

/**
 * @brief Keep stalled queries live alongside a healthy query, then check resource recovery.
 * @param ntpPort Healthy NTP fixture port.
 * @param quietPort Fixture UDP port that drops every request.
 */
void TestReactor(std::uint16_t ntpPort, std::uint16_t quietPort) {
    constexpr std::string_view host   = "127.0.0.1";
    const auto                 before = std::chrono::steady_clock::now();
    {
        auto dropped = NtpClient::QueryAsync(host, quietPort, 1500ms);
    }
    Expect(std::chrono::steady_clock::now() - before < 1s, "future destructor waited for I/O");

    auto expired = NtpClient::QueryAsync(host, quietPort, 30ms);
    ExpectPendingError(expired, ErrorKind::TIMEOUT);

    // Warm all four reactors and let the abandoned future reach its deadline before sampling.
    auto settle = NtpClient::QueryAsync(host, quietPort, 1600ms);
    ExpectPendingError(settle, ErrorKind::TIMEOUT);
#ifdef __APPLE__
    const auto baseline = Resources();
#endif
    const int count = std::getenv("NET_TRANSPORT_STRESS") ? 4000 : 128;
    for (int round = 0; round < 3; ++round) {
        Net::StopSource                    cancel;
        std::vector<std::future<NtpSample>> stalled;
        stalled.reserve(count);
        for (int index = 0; index < count; ++index) {
            stalled.push_back(NtpClient::QueryAsync(host, quietPort, 8s, cancel.get_token()));
        }
        Expect(
            NtpClient::QueryAsync(host, ntpPort, 2s).get().stratum_ == 2,
            "healthy query was blocked behind stalled sockets");
#ifdef __APPLE__
        const auto activeDeadline = std::chrono::steady_clock::now() + 2s;
        auto       active         = Resources();
        while (active.first < baseline.first + count &&
               std::chrono::steady_clock::now() < activeDeadline) {
            std::this_thread::sleep_for(5ms);
            active = Resources();
        }
        Expect(active.first == baseline.first + count, "stalled queries did not all reach I/O");
        Expect(active.second == baseline.second, "stalled queries created extra worker threads");
#endif
        cancel.request_stop();
        for (auto& query : stalled) {
            ExpectPendingError(query, ErrorKind::CANCELLED);
        }
#ifdef __APPLE__
        Expect(Resources() == baseline, "protocol cancellation leaked a descriptor or thread");
#endif
    }
    std::cout << "Net protocol reactor recovered after 3 rounds of " << count
              << " simultaneous stalled UDP operations\n";
}

}  // namespace
}  // namespace Net

/**
 * @brief Run transport tests against the supplied loopback ports.
 * @param argc Number of arguments.
 * @param argv Loopback ports for IPv4 and IPv6, followed by optional TLS ports and CA.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    if (argc != 10 && argc != 14) {
        return 2;
    }
    try {
#ifndef _WIN32
        {
            const Net::Detail::Datagram udp("127.0.0.1", 123);
            const auto flags = fcntl(udp.Handle(), F_GETFD);
            Net::Expect(flags >= 0 && (flags & FD_CLOEXEC), "UDP socket survives exec");
        }
#endif
        Net::TestReactor(
            static_cast<std::uint16_t>(std::stoi(argv[3])),
            static_cast<std::uint16_t>(std::stoi(argv[6])));
        Net::TestShardSaturation(static_cast<std::uint16_t>(std::stoi(argv[3])));
        Net::TestFtp(argv[1]);
        Net::TestMqtt(argv[2]);
        Net::TestUdp(
            static_cast<std::uint16_t>(std::stoi(argv[3])),
            static_cast<std::uint16_t>(std::stoi(argv[4])),
            static_cast<std::uint16_t>(std::stoi(argv[5])),
            static_cast<std::uint16_t>(std::stoi(argv[6])),
            static_cast<std::uint16_t>(std::stoi(argv[7])));
        Net::TestIpv6(
            static_cast<std::uint16_t>(std::stoi(argv[8])),
            static_cast<std::uint16_t>(std::stoi(argv[9])));
        if (argc == 14) {
            Net::TestFtp(argv[10], argv[12]);
            Net::TestMqtt(argv[11], argv[12]);
            Net::TestFtp(argv[13], argv[12], true);
        }
        std::cout << "Net transport tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

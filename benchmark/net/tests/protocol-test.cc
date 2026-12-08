/**
 * @file protocol-test.cc
 * @brief Tests mail against loopback fixtures and packet decoding against offline captures.
 */

#include "async-callback-test.h"
#include "../../../components/net/protocol/capture/packet-decoder.h"
#include "../../../components/net/core/error.h"
#include "../../../components/net/protocol/mail/client.h"

#ifdef NXR_NET_TEST_CAPTURE
#include "../../../components/net/core/io-task.h"
#include "../../../components/net/core/io-wait.h"
#include "../../../components/net/protocol/capture/packet-sniffer.h"
#include "../../../components/net/protocol/ping/client.h"
#include <common/functional/scope-exit.h>
#endif

#include <array>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace Net {
namespace {

using namespace std::chrono_literals;

constexpr std::string_view kMessage = "Subject: Net fixture\r\n\r\n.Test body\r\n";
constexpr std::array       kRecipients{
    std::string_view{"first@example.test"},
    std::string_view{"second@example.test"}};

/**
 * @brief Stop the test when an expectation fails.
 * @param condition Expected true value.
 * @param message Failure diagnostic.
 */
void Expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verify the portable decoder against Ethernet, tunnel and truncated input.
 */
void VerifyPacketDecoder() {
    constexpr std::array<std::uint8_t, 28> echo{0x45, 0, 0,   28, 0,    0,    0,   0, 64, 1,
                                                0,    0, 127, 0,  0,    1,    127, 0, 0,  1,
                                                8,    0, 0,   0,  0x12, 0x34, 0,   3};
    const auto                             ip   = PacketDecoder::DecodeIp(echo);
    const auto*                            icmp = ip ? std::get_if<IcmpPacket>(&*ip) : nullptr;
    Expect(
        icmp && icmp->identifier_ == 0x1234 && icmp->sequence_ == 3, "tunnel ICMP was not decoded");
    for (std::size_t size = 0; size < echo.size(); ++size) {
        Expect(!PacketDecoder::DecodeIp(std::span(echo).first(size)), "truncated ICMP was decoded");
    }

    std::array<std::uint8_t, 42> arp{};
    arp[12]          = 0x08;
    arp[13]          = 0x06;
    arp[15]          = 1;
    arp[16]          = 0x08;
    arp[18]          = 6;
    arp[19]          = 4;
    arp[21]          = 1;
    const auto frame = PacketDecoder::DecodeEthernet(arp);
    Expect(frame && std::holds_alternative<ArpPacket>(*frame), "Ethernet ARP was not decoded");
    for (std::size_t size = 0; size < arp.size(); ++size) {
        Expect(
            !PacketDecoder::DecodeEthernet(std::span(arp).first(size)),
            "truncated ARP was decoded");
    }
    arp[18] = 7;
    Expect(!PacketDecoder::DecodeEthernet(arp), "ARP with invalid address widths was decoded");
}

/**
 * @brief Check the Net error category produced by an operation.
 * @param operation Operation expected to throw.
 * @param kind Required failure category.
 */
template <typename Operation>
void ExpectError(Operation operation, ErrorKind kind) {
    try {
        operation();
    } catch (const Error& error) {
        Expect(error.Kind() == kind, error.what());
        return;
    }
    throw std::runtime_error("Expected a Net error");
}

/**
 * @brief Build the fixture server URL for one service.
 * @param scheme Mail protocol scheme.
 * @param port Fixture listener port.
 * @return Absolute mail origin.
 */
std::string Origin(std::string_view scheme, const char* port) {
    return std::string(scheme) + "://localhost:" + port;
}

/**
 * @brief Check synchronous and asynchronous SMTP, IMAP and POP3 operations.
 * @param options One set of protected or plaintext loopback mail origins.
 */
void VerifyMail(const MailOptions& options) {
    MailClient client(options);
    client.Send("sender@example.test", kRecipients, kMessage);
    std::future<void> sent;
    {
        MailClient temporary(options);
        sent = temporary.SendAsync("sender@example.test", kRecipients, std::string(kMessage));
    }
    sent.get();
    TestSupport::CallbackResult<void>([&](auto callback) {
        return client.SendWithCallback("sender@example.test", kRecipients, kMessage, std::move(callback));
    });
    Expect(TestSupport::CallbackResult<std::string>([&](auto callback) {
               return client.ListImapWithCallback(std::move(callback));
           }).find("INBOX") != std::string::npos, "IMAP callback lost INBOX");
    Expect(TestSupport::CallbackResult<std::string>([&](auto callback) {
               return client.FetchImapWithCallback(7, std::move(callback));
           }) == kMessage, "IMAP callback changed the message");
    Expect(TestSupport::CallbackResult<std::string>([&](auto callback) {
               return client.ListPop3WithCallback(std::move(callback));
           }).starts_with("1 "), "POP3 callback lost the listing");
    Expect(TestSupport::CallbackResult<std::string>([&](auto callback) {
               return client.FetchPop3WithCallback(1, std::move(callback));
           }) == kMessage, "POP3 callback changed the message");

    Expect(client.ListImap().find("INBOX") != std::string::npos, "IMAP did not list INBOX");
    Expect(
        client.ListImapAsync().get().find("INBOX") != std::string::npos,
        "async IMAP listing failed");
    Expect(client.FetchImap(7) == kMessage, "IMAP changed the retrieved message");
    Expect(
        client.FetchImapAsync(7, "Archive/2026").get() == kMessage, "async IMAP retrieval failed");
    Expect(client.ListPop3().starts_with("1 "), "POP3 did not list the mailbox");
    Expect(client.ListPop3Async().get().starts_with("1 "), "async POP3 listing failed");
    Expect(client.FetchPop3(1) == kMessage, "POP3 did not preserve dot-stuffed content");
    Expect(client.FetchPop3Async(1).get() == kMessage, "async POP3 retrieval failed");

    auto limited               = options;
    limited.max_message_bytes_ = 8;
    ExpectError(
        [&] { static_cast<void>(MailClient(limited).FetchPop3(1)); },
        ErrorKind::RESPONSE_TOO_LARGE);
    auto oversizedImap = MailClient(limited).FetchImapAsync(7);
    ExpectError([&] { static_cast<void>(oversizedImap.get()); }, ErrorKind::RESPONSE_TOO_LARGE);
    auto missingPop3 = client.FetchPop3Async(2);
    ExpectError([&] { static_cast<void>(missingPop3.get()); }, ErrorKind::TRANSPORT);
    ExpectError([&] { static_cast<void>(client.FetchImap(8)); }, ErrorKind::TRANSPORT);

    auto wrongPassword      = options;
    wrongPassword.password_ = "rejected";
    const MailClient rejectedClient(wrongPassword);
    ExpectError(
        [&] { rejectedClient.Send("sender@example.test", kRecipients, kMessage); },
        ErrorKind::TRANSPORT);
    auto deniedImap = rejectedClient.ListImapAsync();
    auto deniedPop3 = rejectedClient.ListPop3Async();
    ExpectError([&] { static_cast<void>(deniedImap.get()); }, ErrorKind::TRANSPORT);
    ExpectError([&] { static_cast<void>(deniedPop3.get()); }, ErrorKind::TRANSPORT);
    Net::StopSource stop;
    stop.request_stop();
    auto cancelled = client.FetchImapAsync(7, "INBOX\r", stop.get_token());
    ExpectError([&] { static_cast<void>(cancelled.get()); }, ErrorKind::CANCELLED);
    auto invalidMailbox = client.FetchImapAsync(7, "INBOX\r");
    bool rejected       = false;
    try {
        static_cast<void>(invalidMailbox.get());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Expect(rejected, "invalid IMAP mailbox did not fail through its future");
    Expect(
        client.FetchImap(7) == kMessage && client.FetchPop3(1) == kMessage,
        "mail client did not recover after rejected transfers");
}

/**
 * @brief Check required TLS, transfer deadlines and active cancellation for all mail protocols.
 * @param options Settings for the plaintext mail fixtures without STARTTLS or STLS.
 * @param stallPort Listener that does not send a greeting.
 */
void VerifyMailFailures(MailOptions options, const char* stallPort) {
    options.require_tls_ = true;
    const MailClient required(options);
    ExpectError(
        [&] { required.Send("sender@example.test", kRecipients, kMessage); }, ErrorKind::TRANSPORT);
    ExpectError([&] { static_cast<void>(required.ListImap()); }, ErrorKind::TRANSPORT);
    ExpectError([&] { static_cast<void>(required.ListPop3()); }, ErrorKind::TRANSPORT);
    options.smtp_url_    = Origin("smtp", stallPort);
    options.imap_url_    = Origin("imap", stallPort);
    options.pop3_url_    = Origin("pop3", stallPort);
    options.require_tls_ = false;
    options.timeout_     = 120ms;
    const MailClient deadline(options);
    auto             smtp = deadline.SendAsync("sender@example.test", kRecipients, kMessage);
    auto             imap = deadline.ListImapAsync();
    auto             pop3 = deadline.ListPop3Async();
    Expect(
        smtp.wait_for(2s) == std::future_status::ready &&
            imap.wait_for(2s) == std::future_status::ready &&
            pop3.wait_for(2s) == std::future_status::ready,
        "mail connections did not honor their deadlines");
    ExpectError([&] { smtp.get(); }, ErrorKind::TIMEOUT);
    ExpectError([&] { static_cast<void>(imap.get()); }, ErrorKind::TIMEOUT);
    ExpectError([&] { static_cast<void>(pop3.get()); }, ErrorKind::TIMEOUT);

    options.timeout_ = 3s;
    const MailClient waiting(options);
    Net::StopSource stop;
    smtp = waiting.SendAsync("sender@example.test", kRecipients, kMessage, stop.get_token());
    imap = waiting.ListImapAsync(stop.get_token());
    pop3 = waiting.ListPop3Async(stop.get_token());
    Expect(smtp.wait_for(60ms) == std::future_status::timeout, "stalled SMTP finished early");
    stop.request_stop();
    Expect(
        smtp.wait_for(1s) == std::future_status::ready &&
            imap.wait_for(1s) == std::future_status::ready &&
            pop3.wait_for(1s) == std::future_status::ready,
        "mail cancellations did not wake the pending transfers");
    ExpectError([&] { smtp.get(); }, ErrorKind::CANCELLED);
    ExpectError([&] { static_cast<void>(imap.get()); }, ErrorKind::CANCELLED);
    ExpectError([&] { static_cast<void>(pop3.get()); }, ErrorKind::CANCELLED);
}

/**
 * @brief Reject TLS certificates that do not cover the requested mail hostname.
 * @param options Secure mail fixture settings with a certificate for localhost.
 */
void VerifyMailTlsName(MailOptions options) {
    for (auto* endpoint : {&options.smtp_url_, &options.imap_url_, &options.pop3_url_}) {
        endpoint->replace(endpoint->find("localhost"), sizeof("localhost") - 1, "127.0.0.1");
    }
    const MailClient mismatched(options);
    ExpectError(
        [&] { mismatched.Send("sender@example.test", kRecipients, kMessage); },
        ErrorKind::TRANSPORT);
    ExpectError([&] { static_cast<void>(mismatched.ListImap()); }, ErrorKind::TRANSPORT);
    ExpectError([&] { static_cast<void>(mismatched.ListPop3()); }, ErrorKind::TRANSPORT);
}

/**
 * @brief Verify that IMAP authentication uses the capabilities advertised inside TLS.
 */
void VerifyImapTlsCapabilities(
    MailOptions options,
    const char* loginPort,
    const char* disabledPort,
    const char* challengePort) {
    options.imap_url_ = Origin("imap", disabledPort);
    auto disabled = MailClient(options).ListImapAsync();
    ExpectError([&] { static_cast<void>(disabled.get()); }, ErrorKind::TRANSPORT);

#ifndef NXR_NET_TEST_IMAP_STARTTLS_LOGIN
    const auto* required = std::getenv("NET_REQUIRE_IMAP_STARTTLS_LOGIN");
    if (!required || std::string_view(required) != "1") {
        return;
    }
#endif
    options.imap_url_ = Origin("imap", loginPort);
    const MailClient legacy(options);
    try {
        Expect(legacy.ListImap().find("INBOX") != std::string::npos, "STARTTLS LOGIN did not list INBOX");
        Expect(legacy.FetchImapAsync(7).get() == kMessage, "STARTTLS LOGIN could not retrieve mail");
    } catch (const Error& error) {
        throw std::runtime_error(std::string("STARTTLS LOGIN failed: ") + error.what());
    }
    options.imap_url_ = Origin("imap", challengePort);
    Expect(
        MailClient(options).ListImap().find("INBOX") != std::string::npos,
        "STARTTLS SASL challenge did not list INBOX");
}

#ifdef NXR_NET_TEST_CAPTURE
/**
 * @brief Hold one reactor slot until the test cancels its parked operations.
 * @return Suspended task with no network traffic.
 */
Detail::IoTask<void> ParkCaptureReactorSlot() {
    co_await Detail::AwaitTime(Detail::IoState::Clock::time_point::max());
    co_return std::monostate{};
}

/**
 * @brief Verify that a rejected asynchronous capture can be retried with the same source.
 * @param ethernet Path to a saved capture containing decoded packets.
 */
void VerifyCaptureAdmissionRetry(const char* ethernet) {
    auto       capture = PacketSniffer::OpenFile(ethernet);
    StopSource stop;
    const auto release = XOS::Common::ScopeExit([&stop]() noexcept { stop.request_stop(); });
    std::vector<std::future<void>> parked;
    constexpr std::size_t          kMaxSlotsToTry = 8192;
    bool                           saturated      = false;

    // Park timer-only tasks to make admission failure deterministic without opening sockets.
    for (std::size_t index = 0; index < kMaxSlotsToTry; ++index) {
        try {
            parked.push_back(ParkCaptureReactorSlot().Start(
                Detail::IoState::Clock::time_point::max(), stop.get_token()));
        } catch (const Error& error) {
            if (error.Kind() != ErrorKind::BACKPRESSURE) {
                throw;
            }
            saturated = true;
            break;
        }
    }
    Expect(saturated, "Capture test did not fill the network reactor");

    auto offline = PacketSniffer::OpenFile(ethernet);
    auto packet  = offline.NextAsync(0ms);
    Expect(
        packet.wait_for(0ms) == std::future_status::ready && packet.get().has_value(),
        "Offline capture read depended on the occupied reactor");
    ExpectError(
        [&] {
            static_cast<void>(std::move(capture).CaptureAsync([](const CapturedPacket&) {}, 1s));
        },
        ErrorKind::BACKPRESSURE);

    stop.request_stop();
    for (auto& task : parked) {
        ExpectError([&] { task.get(); }, ErrorKind::CANCELLED);
    }
    unsigned int delivered = 0;
    auto retry = std::move(capture).CaptureAsync([&](const CapturedPacket&) { ++delivered; }, 1s);
    retry.get();
    Expect(delivered == 3, "Rejected capture changed the source or its read position");
}

/**
 * @brief Check native parser timestamps, multiple link types and strict record framing.
 * @param directory Directory populated by the loopback test fixture.
 */
void VerifyNativeCaptureFiles(const std::filesystem::path& directory) {
    auto nano = PacketSniffer::OpenFile(directory / "nano.pcap");
    const auto first = nano.Next().value();
    Expect(first.timestamp_ == 21s + 987654us && first.captured_size_ == 28 &&
        first.wire_size_ == 38 && !nano.Next(), "Big-endian PCAP metadata changed");

    auto mixed = PacketSniffer::OpenFile(directory / "mixed.pcapng");
    const auto enhanced = mixed.Next().value();
    const auto legacy = mixed.Next().value();
    const auto simple = mixed.Next().value();
    Expect(enhanced.timestamp_ == 1s + 250123us && enhanced.wire_size_ == 38 &&
        legacy.timestamp_ == 500ms && simple.timestamp_ == 0us && !mixed.Next(),
        "PCAPNG section, interface, or packet timestamps changed");
    for (const auto* name : {"truncated.pcap", "bad-block.pcapng"}) {
        ExpectError([&] {
            static_cast<void>(PacketSniffer::OpenFile(directory / name));
        }, ErrorKind::TRANSPORT);
    }
}

/**
 * @brief Validate capture metadata, ARP and ICMP decoding, EOF and asynchronous delivery.
 * @param ethernet Saved Ethernet capture with tagged, fragmented and truncated frames.
 * @param loopback Saved BSD loopback capture.
 */
void VerifyCapture(const char* ethernet, const char* loopback) {
    auto        capture = PacketSniffer::OpenFile(ethernet);
    const auto  first   = capture.Next().value();
    const auto& arp     = std::get<ArpPacket>(first.payload_);
    Expect(
        first.timestamp_ == 7s + 123us && first.captured_size_ == 50, "capture metadata changed");
    Expect(
        arp.operation_ == 1 && arp.sender_mac_[0] == 0xaa && arp.target_ip_[3] == 2,
        "ARP decode failed");

    const auto v4 = std::get<IcmpPacket>(capture.NextAsync(1s).get().value().payload_);
    Expect(
        v4.ip_version_ == 4 && v4.type_ == 8 && v4.identifier_ == 0xab && v4.sequence_ == 0x7a,
        "IPv4 ICMP echo decode failed");
    const auto v6 = std::get<IcmpPacket>(capture.Next().value().payload_);
    Expect(
        v6.ip_version_ == 6 && v6.type_ == 128 && v6.identifier_ == 0xcd && v6.sequence_ == 0x7b &&
            v6.destination_ip_[15] == 2,
        "IPv6 extension or echo decode failed");
    Expect(!capture.Next(), "capture did not finish at EOF");
    Expect(!capture.NextAsync(1s).get(), "asynchronous capture did not finish at EOF");
    auto callbackCapture = PacketSniffer::OpenFile(ethernet);
    Expect(TestSupport::CallbackResult<std::optional<CapturedPacket>>([&](auto callback) {
               return callbackCapture.NextWithCallback(std::move(callback));
           }).has_value(), "Packet callback omitted the first captured packet");
    const auto callbackCount = std::make_shared<unsigned>(0);
    TestSupport::CallbackResult<void>([&](auto callback) {
        return PacketSniffer::OpenFile(loopback).CaptureWithCallback(
            [callbackCount](const auto&) { ++*callbackCount; }, 1s, std::move(callback));
    });
    Expect(*callbackCount != 0, "Capture completion preceded packet delivery");
    Net::StopSource cancelled;
    cancelled.request_stop();
    auto detached = PacketSniffer::OpenFile(ethernet).NextAsync(1s, cancelled.get_token());
    Expect(!detached.get(), "pre-cancelled asynchronous read returned a packet");

    std::thread::id dispatcher;
    PingClient ping;
    ping.PingAsync("unsupported://probe", [&](PingResult) {
        dispatcher = std::this_thread::get_id();
    }).get();
    unsigned int count = 0;
    auto         read  = PacketSniffer::OpenFile(loopback).CaptureAsync(
        [&](const CapturedPacket& packet) {
            Expect(std::this_thread::get_id() == dispatcher, "Capture and Ping used different callback threads");
            const auto& icmp = std::get<IcmpPacket>(packet.payload_);
            Expect(icmp.source_ip_[0] == 192 && icmp.sequence_ == count, "capture packet out of order");
            ++count;
        },
        2s);
    read.get();
    Expect(
        count == 16385, "background capture did not deliver the complete burst before its deadline");

    auto failed = PacketSniffer::OpenFile(ethernet).CaptureAsync(
        [](const CapturedPacket&) { throw Error(ErrorKind::TRANSPORT, "capture callback failed"); },
        1s);
    ExpectError([&] { failed.get(); }, ErrorKind::TRANSPORT);
    Expect(PacketSniffer::OpenFile(ethernet).Next().has_value(), "capture could not be reopened");

    Net::StopSource stop;
    auto             stopped = PacketSniffer::OpenFile(ethernet);
    std::optional<PacketSniffer> moved;
    count                    = 0;
    stopped.Capture(
        [&](const CapturedPacket&) {
            ++count;
            ExpectError([&] { static_cast<void>(stopped.Next()); }, ErrorKind::BACKPRESSURE);
            ExpectError(
                [&] {
                    static_cast<void>(std::move(stopped).CaptureAsync([](const CapturedPacket&) {}, 1s));
                },
                ErrorKind::BACKPRESSURE);
            moved.emplace(std::move(stopped));
            auto concurrentRead = std::async(std::launch::async, [&] {
                ExpectError([&] { static_cast<void>(moved->Next()); }, ErrorKind::BACKPRESSURE);
            });
            concurrentRead.get();
            stop.request_stop();
        },
        1s,
        stop.get_token());
    Expect(count == 1, "capture did not stop after cancellation");
    Expect(
        moved && std::holds_alternative<IcmpPacket>(moved->Next().value().payload_),
        "a conflicting read changed the capture position");

    Net::StopSource stopAsync;
    count = 0;
    auto stoppedAsync = PacketSniffer::OpenFile(loopback).CaptureAsync(
        [&](const CapturedPacket&) {
            if (++count == 3) {
                stopAsync.request_stop();
            }
        },
        1s,
        stopAsync.get_token());
    stoppedAsync.get();
    Expect(count == 3, "background capture delivered packets after cancellation");

    Net::StopSource   stopBlocked;
    std::promise<void> release;
    auto               entered = std::make_shared<std::promise<void>>();
    auto               started = entered->get_future();
    auto blocked = PacketSniffer::OpenFile(ethernet).CaptureAsync(
        [entered, gate = release.get_future().share()](const CapturedPacket&) {
            entered->set_value();
            gate.wait();
        },
        2s,
        stopBlocked.get_token());
    Expect(started.wait_for(1s) == std::future_status::ready, "capture callback never started");
    Net::StopSource stopQueued;
    const auto      unexpected      = std::make_shared<std::atomic<unsigned>>(0);
    const auto      countUnexpected = [unexpected](const CapturedPacket&) { ++*unexpected; };
    auto            queued =
        PacketSniffer::OpenFile(ethernet).CaptureAsync(countUnexpected, 5s, stopQueued.get_token());
    auto       expiring = PacketSniffer::OpenFile(ethernet).CaptureAsync(countUnexpected, 50ms);
    const bool queuedWasWaiting = queued.wait_for(25ms) == std::future_status::timeout;
    stopQueued.request_stop();
    const bool cancelledWithoutDispatch = queued.wait_for(500ms) == std::future_status::ready;
    const bool expiredWithoutDispatch   = expiring.wait_for(500ms) == std::future_status::ready;

    stopBlocked.request_stop();
    const bool activeStillRunning = blocked.wait_for(50ms) == std::future_status::timeout;
    release.set_value();
    Expect(queuedWasWaiting && cancelledWithoutDispatch, "queued capture stalled on cancellation");
    Expect(expiredWithoutDispatch, "queued capture ignored its deadline");
    Expect(activeStillRunning, "capture finished before its running callback returned");
    Expect(blocked.wait_for(1s) == std::future_status::ready, "callback did not wake capture");
    blocked.get();
    queued.get();
    expiring.get();
    Expect(unexpected->load() == 0, "an abandoned capture invoked its callback");

    // Even a pre-cancelled capture must release application-owned state off the I/O reactor.
    std::promise<void> releaseOwner;
    auto               retired       = std::make_shared<std::promise<std::thread::id>>();
    auto               retiredThread = retired->get_future();
    auto               owner         = std::shared_ptr<int>(
        new int{}, [retired, gate = releaseOwner.get_future().share()](int* value) {
            delete value;
            retired->set_value(std::this_thread::get_id());
            gate.wait();
        });
    auto abandoned = PacketSniffer::OpenFile(ethernet).CaptureAsync(
        [owner = std::move(owner)](const CapturedPacket&) { static_cast<void>(owner); },
        1s,
        cancelled.get_token());
    const bool ownerRetired = retiredThread.wait_for(1s) == std::future_status::ready;
    const bool ioFinished   = abandoned.wait_for(500ms) == std::future_status::ready;
    releaseOwner.set_value();
    Expect(
        ownerRetired && retiredThread.get() == dispatcher,
        "Capture released user state on the I/O thread");
    Expect(ioFinished, "Capture completion waited for an application-owned destructor");
    abandoned.get();
}
#endif

}  // namespace
}  // namespace Net

/**
 * @brief Exercise the protocol APIs with addresses and captures provided by the fixture.
 * @param argc Number of arguments.
 * @param argv Plain mail ports, stall port, capture paths and optional TLS mail ports and CA file.
 * @return Zero when all protocol assertions pass.
 */
int main(int argc, char** argv) {
    try {
#ifdef NXR_NET_TEST_CAPTURE
        if (argc == 3 && std::string_view(argv[1]) == "--capture-files") {
            Net::VerifyPacketDecoder();
            Net::VerifyNativeCaptureFiles(argv[2]);
            std::cout << "Net offline capture file tests passed\n";
            return 0;
        }
#endif
        if (argc != 7 && argc != 17) {
            return 2;
        }
        Net::VerifyPacketDecoder();
#ifdef NXR_NET_TEST_CAPTURE
        Net::VerifyCaptureAdmissionRetry(argv[5]);
        Net::VerifyCapture(argv[5], argv[6]);
        Net::VerifyNativeCaptureFiles(std::filesystem::path(argv[5]).parent_path());
        Net::Expect(
            Net::PacketSniffer::OpenFile("-").Next().has_value(),
            "A capture named '-' was not read from disk");
#endif
        const Net::MailOptions plain{
            .smtp_url_    = Net::Origin("smtp", argv[1]),
            .imap_url_    = Net::Origin("imap", argv[2]),
            .pop3_url_    = Net::Origin("pop3", argv[3]),
            .username_    = "fixture",
            .password_    = "password",
            .require_tls_ = false};
        Net::VerifyMail(plain);
        Net::VerifyMailFailures(plain, argv[4]);
        if (argc == 17) {
            const Net::MailOptions secure{
                .smtp_url_ = Net::Origin("smtps", argv[7]),
                .imap_url_ = Net::Origin("imaps", argv[8]),
                .pop3_url_ = Net::Origin("pop3s", argv[9]),
                .username_ = "fixture",
                .password_ = "password",
                .ca_file_  = argv[10]};
            Net::VerifyMail(secure);
            Net::VerifyMailTlsName(secure);
            auto upgraded = secure;
            upgraded.smtp_url_ = "smtp://localhost:" + std::string(argv[11]);
            upgraded.imap_url_ = "imap://localhost:" + std::string(argv[12]);
            upgraded.pop3_url_ = "pop3://localhost:" + std::string(argv[13]);
            Net::VerifyMail(upgraded);
            Net::VerifyMailTlsName(upgraded);
            Net::VerifyImapTlsCapabilities(upgraded, argv[14], argv[15], argv[16]);
        }
        std::cout << "Net protocol tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

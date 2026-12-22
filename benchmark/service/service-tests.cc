/**
 * @file service-tests.cc
 * @brief Starts concurrent listeners for the service wire integration tests.
 */

#include <service/service.h>
#ifdef _WIN32
#include "../../components/service/backend/backend.h"
#endif

#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace {

#ifdef _WIN32
// Exercise cancellation before a pending accept or datagram receive is drained.
bool CheckPendingIo() {
    auto backend = XOS::Service::Detail::CreateBackend();
    for (bool udp : {false, true}) {
        std::uintptr_t id = 0;
        std::uint16_t port = 0;
        if (backend->Bind({}, udp, id, port) || backend->Read(id) ||
            backend->Read(id) != std::errc::operation_in_progress) {
            return false;
        }
        backend->Close(id);
        if (backend->Read(id) != std::errc::bad_file_descriptor ||
            backend->Write(id, "closed") != std::errc::bad_file_descriptor) {
            return false;
        }
        XOS::Service::Detail::IoEvent event;
        if (backend->Wait(1000, event) || event.socket_ != 0 ||
            backend->Read(id) != std::errc::bad_file_descriptor) {
            return false;
        }
    }
    return true;
}
#endif

/**
 * @brief Fail the fixture if a callback runs on a different thread.
 * @param owner Thread which created and runs the event loop.
 */
void CheckThread(std::thread::id owner) {
    if (std::this_thread::get_id() != owner) {
        throw std::runtime_error("service callback ran on another thread");
    }
}

/**
 * @brief Verify that a stop from another thread interrupts a long idle poll.
 * @param loop Event loop before any listeners are registered.
 * @return True if the wait was interrupted and the stop request was cleared by Run.
 */
bool CheckWake(XOS::Service::EventLoop& loop) {
    using namespace std::chrono_literals;
    const auto started = std::chrono::steady_clock::now();
    std::jthread worker([&] {
        std::this_thread::sleep_for(20ms);
        loop.Stop();
    });
    const auto error = loop.Poll(5s);
    worker.join();
    return !error && std::chrono::steady_clock::now() - started < 3s && !loop.Run();
}

/**
 * @brief Verify capabilities and startup failures without entering the event loop.
 */
bool CheckListeners(XOS::Service::EventLoop& loop) {
    using namespace XOS::Service;
    const auto invalid = std::make_error_code(std::errc::invalid_argument);
    constexpr std::array plain{
        Protocol::HTTP, Protocol::WEBSOCKET, Protocol::DNS, Protocol::NTP,
        Protocol::MQTT, Protocol::SMTP, Protocol::IMAP, Protocol::POP3,
    };
    constexpr std::array secure{
        Protocol::HTTPS, Protocol::WSS, Protocol::SMTPS, Protocol::IMAPS,
        Protocol::POP3S, Protocol::SSH, Protocol::SFTP,
    };
    for (const auto protocol : plain) {
        if (!SupportsProtocol(protocol) || !loop.Supports(protocol)) {
            return false;
        }
    }
    bool allSecure = true;
    for (const auto protocol : secure) {
        if (SupportsProtocol(protocol) != loop.Supports(protocol)) {
            return false;
        }
        allSecure &= loop.Supports(protocol);
    }
    // An unavailable protocol takes precedence over missing handlers or credentials.
    const auto setupError = [&](Protocol protocol) {
        return loop.Supports(protocol) ? invalid : std::make_error_code(std::errc::operation_not_supported);
    };
    const auto expected = allSecure ? XOS::SystemSupport::SUPPORTED
                                    : XOS::SystemSupport::PARTIALLY_SUPPORTED;
    return IsCurrentSystemSupported() == expected &&
           loop.ListenHttp({}, {}).error_ == invalid &&
           loop.ListenHttps({}, {}, {}).error_ == setupError(Protocol::HTTPS) &&
           loop.ListenWebSocket({}, {}).error_ == invalid &&
           loop.ListenWss({}, {}, {}).error_ == setupError(Protocol::WSS) &&
           loop.ListenDns({}, {}).error_ == invalid &&
           loop.ListenSmtp({}, {}).error_ == invalid &&
           loop.ListenSmtps({}, {}, {}).error_ == setupError(Protocol::SMTPS) &&
           loop.ListenImap({}, {}).error_ == invalid &&
           loop.ListenImaps({}, {}, {}).error_ == setupError(Protocol::IMAPS) &&
           loop.ListenPop3({}, {}).error_ == invalid &&
           loop.ListenPop3s({}, {}, {}).error_ == setupError(Protocol::POP3S) &&
           loop.ListenSsh({}, {}, {}, {}).error_ == setupError(Protocol::SSH) &&
           loop.ListenSftp({}, {}, {}, {}).error_ == setupError(Protocol::SFTP) &&
           loop.ListenNtp({0, ""}).error_ == invalid &&
           loop.ListenMqtt({0, "invalid-ip"}).error_ == invalid &&
           ServeHttp({}, {}) == invalid;
}

/**
 * @brief Prepare the fixture's credential bytes before registering its listeners.
 */
std::string ReadFixture(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

}  // namespace

/**
 * @brief Start plain servers and optional TLS servers on ephemeral ports.
 * @param argc Argument count.
 * @param argv Optional identity, password, test family, and separate SSH PEM path.
 * @return Zero on normal loop exit, nonzero on startup or dispatch errors.
 */
int main(int argc, char** argv) {
#ifdef _WIN32
    if (!CheckPendingIo()) {
        std::cerr << "IOCP cancellation failed\n";
        return 13;
    }
#endif
    namespace Service        = XOS::Service;
    const auto         owner = std::this_thread::get_id();
    Service::EventLoop loop(65);
    std::uintptr_t     activeWebSocket = 0;
    if (!CheckListeners(loop)) {
        std::cerr << "Unexpected listener capability or startup validation\n";
        return 9;
    }
    if (!CheckWake(loop)) {
        std::cerr << "Stop did not interrupt an idle event loop\n";
        return 12;
    }

    unsigned       errors          = 0;
    std::uintptr_t dnsListenerId   = 0;
    bool           dnsErrorMatched = false;
    if (loop.SetErrorHandler([&](std::uintptr_t id, std::error_code error) {
            CheckThread(owner);
            if (id != 0 && error == std::errc::permission_denied) {
                ++errors;
            } else if (error == std::errc::io_error) {
                dnsErrorMatched = id == dnsListenerId;
            }
        })) {
        return 8;
    }

    const Service::EventLoop::HttpHandler http = [&](const Service::HttpRequest& request) {
        CheckThread(owner);
        auto response = Service::HttpResponse::Text({});
        if (request.target_ == "/stop") {
            loop.Stop();
        } else if (request.target_ == "/throws") {
            throw std::system_error(std::make_error_code(std::errc::permission_denied));
        } else if (request.target_ == "/errors") {
            response.body_ = std::to_string(errors);
        } else if (request.target_ == "/dns-error") {
            response.body_ = dnsErrorMatched ? "matched" : "unmatched";
        } else if (request.target_ == "/websocket-state") {
            response.body_ = activeWebSocket == 0 ? "closed" : "open";
        } else if (request.target_ == "/push") {
            if (const auto error = loop.SendWebSocket(activeWebSocket, "push")) {
                throw std::system_error(error);
            }
        } else if (request.target_ == "/large") {
            response.body_.assign(256 * 1024, 'x');
        } else if (request.target_ == "/reusable") {
            response.body_       = "ready";
            response.keep_alive_ = true;
        } else if (request.target_ == "/reusable-large") {
            response.body_.assign(256 * 1024, 'z');
            response.keep_alive_ = true;
        } else if (request.method_ == "POST") {
            response.body_ = request.body_;
        } else {
            response.body_ = "service ok";
        }
        return response;
    };
    const Service::EventLoop::WebSocketHandler websocket = [&](std::uintptr_t          connection,
                                                               Service::WebSocketEvent event,
                                                               std::string_view        payload) {
        CheckThread(owner);
        if (event == Service::WebSocketEvent::OPEN) {
            activeWebSocket = connection;
        } else if (event == Service::WebSocketEvent::CLOSE && activeWebSocket == connection) {
            activeWebSocket = 0;
        } else if (
            event == Service::WebSocketEvent::TEXT || event == Service::WebSocketEvent::BINARY) {
            if (payload == "throw") {
                throw std::runtime_error("fixture WebSocket handler failed");
            }
            const bool binary = event == Service::WebSocketEvent::BINARY;
            if (const auto error = loop.SendWebSocket(connection, payload, binary)) {
                throw std::system_error(error);
            }
        }
    };
    const auto filter = [](const Service::HttpRequest& request) {
        return request.target_ == "/echo";
    };

    const auto regular    = loop.ListenHttp({}, http, websocket, filter);
    const auto standalone = loop.ListenWebSocket({}, websocket, filter);
    const auto dns        = loop.ListenDns({}, [&](const Service::DnsQuestion& question) {
        CheckThread(owner);
        if (question.name_ == "failure.test.") {
            throw std::system_error(std::make_error_code(std::errc::io_error));
        }
        Service::DnsReply reply;
        if (question.name_ == "example.test." && question.class_ == 1) {
            if (question.type_ == 1) {
                reply.AddA({127, 0, 0, 1});
            } else if (question.type_ == 28) {
                reply.AddAaaa({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1});
            }
        } else if (question.name_ == "large.test.") {
            for (unsigned index = 1; index <= 40; ++index) {
                reply.AddA({127, 0, 0, static_cast<std::uint8_t>(index)});
            }
        } else {
            reply.code_ = 3;
        }
        return reply;
    });
    if (!regular || !standalone || !dns) {
        std::cerr << regular.error_.message() << ' ' << standalone.error_.message() << ' '
                  << dns.error_.message() << '\n';
        return 1;
    }
    dnsListenerId = dns.id_;

    // A failed bind must leave all original listeners working.
    if (loop.ListenHttp({regular.port_}, http)) {
        return 2;
    }
    const auto extra = loop.ListenHttp({}, http);
    if (!extra || !loop.Close(extra.id_) || loop.Close(extra.id_)) {
        return 3;
    }
    const auto httpOnly = loop.ListenHttp({}, http);
    if (!httpOnly) {
        return 3;
    }
    const auto ipv6 = loop.ListenHttp({0, "[::1]"}, http);

    auto                                  inbox   = std::vector<Service::MailboxEntry>{};
    const Service::EventLoop::MailHandler deliver = [&](const Service::MailMessage& message) {
        CheckThread(owner);
        inbox.push_back({static_cast<std::uint32_t>(inbox.size() + 1), message.data_});
        return true;
    };
    const auto recipients = [&](std::string_view address) {
        CheckThread(owner);
        return address == "me@example.test";
    };
    const Service::EventLoop::MailboxHandler mailbox = [&](std::string_view name,
                                                           std::string_view key) {
        CheckThread(owner);
        return name == "me" && key == "secret"
                   ? std::make_shared<const std::vector<Service::MailboxEntry>>(inbox)
                   : nullptr;
    };
    const auto mqttAuth = [&](std::string_view user, std::string_view password) {
        CheckThread(owner);
        return user.empty() && password.empty();
    };
    const auto plain = loop.ListenAll({
        [&] { return loop.ListenSmtp({}, deliver, recipients); },
        [&] { return loop.ListenImap({}, mailbox); },
        [&] { return loop.ListenPop3({}, mailbox); },
        [&] { return loop.ListenNtp({0, "localhost"}); },
        [&] { return loop.ListenMqtt({}, mqttAuth); },
    });
    if (!plain) {
        std::cerr << "Plain listener " << *plain.failed_index_ << ": "
                  << plain.error_.message() << '\n';
        return 7;
    }

    Service::ListenResult https{};
    Service::ListenResult wss{};
    Service::ListenResult smtps{};
    Service::ListenResult imaps{};
    Service::ListenResult pop3s{};
    Service::ListenResult ssh{};
    Service::ListenResult sftp{};
    if (argc >= 3) {
        const Service::TlsOptions identity{argv[1], argv[2]};
        const auto family  = argc >= 4 ? std::string_view(argv[3]) : std::string_view{};
        const bool testTls = family != "ssh";
        const bool testSsh = family != "tls";
        if (testTls) {
            const auto bytes = ReadFixture(identity.identity_);
            const Service::TlsOptions memory{
                .password_ = identity.password_, .identity_bytes_ = bytes};
            if (!loop.Supports(Service::Protocol::HTTPS) ||
                bytes.empty() ||
                loop.ListenHttps({}, {identity.identity_.parent_path() / "missing-cert.p12"}, http)
                        .error_ != std::errc::no_such_file_or_directory ||
                loop.ListenHttps({}, {.identity_bytes_ = "broken bundle"}, http) ||
                loop.ListenHttps(
                    {}, {.identity_ = identity.identity_, .identity_bytes_ = bytes}, http)
                        .error_ != std::errc::invalid_argument) {
                return 4;
            }
            https = loop.ListenHttps({}, memory, http, websocket, filter);
            wss   = loop.ListenWss({}, memory, websocket, filter);
            smtps = loop.ListenSmtps({}, identity, deliver, recipients);
            imaps = loop.ListenImaps({}, memory, mailbox);
            pop3s = loop.ListenPop3s({}, memory, mailbox);
            if (!https || !wss || !smtps || !imaps || !pop3s) {
                std::cerr << https.error_.message() << ' ' << wss.error_.message() << ' '
                          << smtps.error_.message() << ' ' << imaps.error_.message() << ' '
                          << pop3s.error_.message() << '\n';
                return 5;
            }
        }
        if (testSsh) {
            if (!loop.Supports(Service::Protocol::SSH) || !loop.Supports(Service::Protocol::SFTP)) {
                return 10;
            }
            const auto hostKey = argc >= 5 ? Service::TlsOptions{argv[4], {}} : identity;
            const auto keyBytes = ReadFixture(hostKey.identity_);
            const Service::TlsOptions memory{
                .password_ = hostKey.password_, .identity_bytes_ = keyBytes};
            if (keyBytes.empty()) {
                return 11;
            }
            const auto auth    = [&](std::string_view user, std::string_view password) {
                CheckThread(owner);
                return user == "me" && password == "secret";
            };
            ssh = loop.ListenSsh(
                {}, memory, auth, [&](std::string_view user, std::string_view command) {
                    CheckThread(owner);
                    if (command == "large") {
                        return Service::SshResult{std::string(384 * 1024, 's'), 0};
                    }
                    return Service::SshResult{
                        std::string(user) + ": " + std::string(command) + "\n", 7};
                });
            const Service::EventLoop::SftpFiles files{
                {"/readme.txt", "hello from sftp\n"},
                {"/folder/file.txt", "nested file\n"},
                {"/large.bin", std::string(256 * 1024, 'f')}
            };
            sftp = loop.ListenSftp({}, hostKey, auth, files);
            if (!ssh || !sftp) {
                std::cerr << ssh.error_.message() << ' ' << sftp.error_.message() << '\n';
                return 11;
            }
        }
    }
    std::cout << regular.port_ << ' ' << standalone.port_ << ' ' << dns.port_ << ' ' << ipv6.port_
              << ' ' << https.port_ << ' ' << wss.port_ << ' ' << plain.listeners_[0].port_ << ' '
              << plain.listeners_[1].port_ << ' ' << plain.listeners_[2].port_ << ' '
              << plain.listeners_[3].port_ << ' ' << plain.listeners_[4].port_ << ' ' << smtps.port_
              << ' ' << imaps.port_ << ' ' << pop3s.port_ << ' ' << ssh.port_ << ' ' << sftp.port_
              << ' ' << httpOnly.port_ << std::endl;
    if (const auto error = loop.Run()) {
        std::cerr << error.message() << '\n';
        return 6;
    }
    return 0;
}

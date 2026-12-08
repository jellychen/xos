/**
 * @file service-tests.cc
 * @brief Starts concurrent listeners for the service wire integration tests.
 */

#include <service/service.h>

#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace {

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
    namespace Service        = XOS::Service;
    const auto         owner = std::this_thread::get_id();
    Service::EventLoop loop(65);
    std::uintptr_t     activeWebSocket = 0;
    if (!loop.Supports(Service::Protocol::HTTP) || !loop.Supports(Service::Protocol::DNS) ||
        !loop.Supports(Service::Protocol::WEBSOCKET)) {
        return 9;
    }
    if (!CheckWake(loop)) {
        std::cerr << "Stop did not interrupt an idle event loop\n";
        return 12;
    }

    unsigned errors = 0;
    if (loop.SetErrorHandler([&](std::uintptr_t id, std::error_code error) {
            CheckThread(owner);
            if (id != 0 && error == std::errc::permission_denied) {
                ++errors;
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
        } else if (request.target_ == "/push") {
            if (const auto error = loop.SendWebSocket(activeWebSocket, "push")) {
                throw std::system_error(error);
            }
        } else if (request.target_ == "/large") {
            response.body_.assign(256 * 1024, 'x');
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

    // A failed bind must leave all original listeners working.
    if (loop.ListenHttp({regular.port_}, http)) {
        return 2;
    }
    const auto extra = loop.ListenHttp({}, http);
    if (!extra || !loop.Close(extra.id_) || loop.Close(extra.id_)) {
        return 3;
    }
    const auto ipv6 = loop.ListenHttp({0, "::1"}, http);

    auto                                  inbox   = std::vector<Service::MailboxEntry>{};
    const Service::EventLoop::MailHandler deliver = [&](const Service::MailMessage& message) {
        CheckThread(owner);
        inbox.push_back({static_cast<std::uint32_t>(inbox.size() + 1), message.data_});
        return true;
    };
    const auto recipients = [](std::string_view address) { return address == "me@example.test"; };
    const Service::EventLoop::MailboxHandler mailbox = [&](std::string_view name,
                                                           std::string_view key) {
        CheckThread(owner);
        return name == "me" && key == "secret"
                   ? std::make_shared<const std::vector<Service::MailboxEntry>>(inbox)
                   : nullptr;
    };
    const auto smtp = loop.ListenSmtp({}, deliver, recipients);
    const auto imap = loop.ListenImap({}, mailbox);
    const auto pop3 = loop.ListenPop3({}, mailbox);
    const auto ntp  = loop.ListenNtp({});
    const auto mqtt = loop.ListenMqtt({});
    if (!smtp || !imap || !pop3 || !ntp || !mqtt) {
        return 7;
    }

    Service::ListenResult https{};
    Service::ListenResult wss{};
    Service::ListenResult smtps{};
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
                bytes.empty() || loop.ListenHttps({}, {"missing-cert.p12", {}}, http) ||
                loop.ListenHttps({}, {.identity_bytes_ = "broken bundle"}, http) ||
                loop.ListenHttps(
                    {}, {.identity_ = identity.identity_, .identity_bytes_ = bytes}, http)
                        .error_ != std::errc::invalid_argument) {
                return 4;
            }
            https = loop.ListenHttps({}, memory, http, websocket, filter);
            wss   = loop.ListenWss({}, memory, websocket, filter);
            smtps = loop.ListenSmtps({}, identity, deliver, recipients);
            if (!https || !wss || !smtps) {
                std::cerr << https.error_.message() << ' ' << wss.error_.message() << ' '
                          << smtps.error_.message() << '\n';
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
            const auto auth    = [](std::string_view user, std::string_view password) {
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
              << ' ' << https.port_ << ' ' << wss.port_ << ' ' << smtp.port_ << ' ' << imap.port_
              << ' ' << pop3.port_ << ' ' << ntp.port_ << ' ' << mqtt.port_ << ' ' << smtps.port_
              << ' ' << ssh.port_ << ' ' << sftp.port_ << std::endl;
    if (const auto error = loop.Run()) {
        std::cerr << error.message() << '\n';
        return 6;
    }
    return 0;
}

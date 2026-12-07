/**
 * @file service-tests.cc
 * @brief Starts concurrent listeners for the service wire integration tests.
 */

#include <service/service.h>

#include <iostream>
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

}  // namespace

/**
 * @brief Start plain servers and optional TLS servers on ephemeral ports.
 * @param argc Argument count.
 * @param argv Optional certificate and key PEM paths.
 * @return Zero on normal loop exit, nonzero on startup or dispatch errors.
 */
int main(int argc, char** argv) {
    namespace Service        = XOS::Service;
    const auto         owner = std::this_thread::get_id();
    Service::EventLoop loop;

    const Service::EventLoop::HttpHandler http = [&](const Service::HttpRequest& request) {
        CheckThread(owner);
        Service::HttpResponse response{};
        response.headers_.emplace_back("Content-Type", "text/plain; charset=utf-8");
        if (request.target_ == "/stop") {
            loop.Stop();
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
        if (event == Service::WebSocketEvent::TEXT || event == Service::WebSocketEvent::BINARY) {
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

    Service::ListenResult https{};
    Service::ListenResult wss{};
    if (argc == 3) {
        const Service::TlsOptions tls{argv[1], argv[2]};
        if (loop.ListenHttps({}, {"missing-cert.pem", "missing-key.pem"}, http)) {
            return 4;
        }
        https = loop.ListenHttps({}, tls, http, websocket, filter);
        wss   = loop.ListenWss({}, tls, websocket, filter);
        if (!https || !wss) {
            std::cerr << https.error_.message() << ' ' << wss.error_.message() << '\n';
            return 5;
        }
    }
    std::cout << regular.port_ << ' ' << standalone.port_ << ' ' << dns.port_ << ' ' << ipv6.port_
              << ' ' << https.port_ << ' ' << wss.port_ << std::endl;
    if (const auto error = loop.Run()) {
        std::cerr << error.message() << '\n';
        return 6;
    }
    return 0;
}

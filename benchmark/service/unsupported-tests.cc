/**
 * @file unsupported-tests.cc
 * @brief Exercise the public service API on a target without a socket backend.
 */

#include <service/service.h>

/**
 * @brief Verify unsupported operations fail consistently without invoking the application.
 * @return Zero on success, otherwise the failing group of checks.
 */
int main() {
    using namespace XOS::Service;
    EventLoop loop;
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED || loop.IsSupported()) {
        return 1;
    }

    const auto unsupported = std::errc::operation_not_supported;
    const auto unavailable = [&](Protocol protocol, const ListenResult& result) {
        return !SupportsProtocol(protocol) && !loop.Supports(protocol) && !result &&
               result.error_ == unsupported && result.port_ == 0 && result.id_ == 0;
    };
    if (!unavailable(Protocol::HTTP, loop.ListenHttp({}, {})) ||
        !unavailable(Protocol::HTTPS, loop.ListenHttps({}, {}, {})) ||
        !unavailable(Protocol::WEBSOCKET, loop.ListenWebSocket({}, {})) ||
        !unavailable(Protocol::WSS, loop.ListenWss({}, {}, {})) ||
        !unavailable(Protocol::DNS, loop.ListenDns({}, {})) ||
        !unavailable(Protocol::NTP, loop.ListenNtp({})) ||
        !unavailable(Protocol::MQTT, loop.ListenMqtt({})) ||
        !unavailable(Protocol::SMTP, loop.ListenSmtp({}, {})) ||
        !unavailable(Protocol::SMTPS, loop.ListenSmtps({}, {}, {})) ||
        !unavailable(Protocol::IMAP, loop.ListenImap({}, {})) ||
        !unavailable(Protocol::IMAPS, loop.ListenImaps({}, {}, {})) ||
        !unavailable(Protocol::POP3, loop.ListenPop3({}, {})) ||
        !unavailable(Protocol::POP3S, loop.ListenPop3s({}, {}, {})) ||
        !unavailable(Protocol::SSH, loop.ListenSsh({}, {}, {}, {})) ||
        !unavailable(Protocol::SFTP, loop.ListenSftp({}, {}, {}, {}))) {
        return 2;
    }

    bool called = false;
    const auto batch = loop.ListenAll({[&] {
        called = true;
        return loop.ListenNtp({});
    }});
    if (called || batch || batch.error_ != unsupported || batch.failed_index_ != 0 ||
        !batch.listeners_.empty() || !loop.ListenAll({}) || ServeHttp({}, {}) != unsupported) {
        return 3;
    }
    loop.Stop();
    if (loop.Run() != unsupported || loop.Poll() != unsupported ||
        loop.SendWebSocket(1, "hello") != unsupported || loop.SetErrorHandler({}) != unsupported ||
        loop.Close(1) || loop.Close(ListenResult{})) {
        return 4;
    }
    return 0;
}

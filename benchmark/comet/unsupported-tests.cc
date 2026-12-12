/**
 * @file unsupported-tests.cc
 * @brief Exercise the public API without exceptions, sockets, timers or worker threads.
 */

#include <comet/comet.h>

#include <cstdio>

namespace {

using namespace XOS::Comet;

bool CheckTransport(TransportProtocol transport) {
    constexpr auto     unsupported = std::errc::operation_not_supported;
    unsigned           calls       = 0;
    const EventHandler events      = [&](const Event&) { ++calls; };
    const PushHandler  completion  = [&](const PushResult&) { ++calls; };
    const std::byte    bytes[]     = {std::byte{1}};

    ClientOptions options;
    options.transport_      = transport;
    options.endpoint_.port_ = 9000;
    options.session_id_     = "client";
    options.verification_   = "token";
    ServerOptions listener;
    listener.transport_ = transport;
    {
        Client client(options, events);
        Server server(listener, events, [&](std::string_view, std::string_view) {
            ++calls;
            return true;
        });
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (client.Start() != unsupported || client.SendHello() != unsupported ||
                server.Start() != unsupported || server.SetPassphrase("token") != unsupported ||
                server.RemovePassphrase("token") ||
                server.PushText("client", "text", Compression::NONE, completion) != unsupported ||
                server.PushBinary("client", bytes, Compression::LZ4, completion) != unsupported ||
                server.BroadcastText("text", Compression::LZ4, completion) != unsupported ||
                server.BroadcastBinary(bytes, Compression::NONE, completion) != unsupported) {
                return false;
            }
            if (client.GetState() != State::IDLE || server.GetState() != State::IDLE ||
                server.GetOnlineCount() != 0) {
                return false;
            }
            client.Stop();
            server.Stop();
            if (client.GetState() != State::IDLE || server.GetState() != State::IDLE) {
                return false;
            }
        }
    }
    return calls == 0;
}

}  // namespace

int main() {
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED ||
        !CheckTransport(TransportProtocol::TCP) || !CheckTransport(TransportProtocol::KCP) ||
        !MakeError(Error::HEARTBEAT_TIMEOUT) || GetSessionShard("client", 4) >= 4) {
        std::fprintf(stderr, "Comet unsupported API contract failed\n");
        return 1;
    }
    return 0;
}

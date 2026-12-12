/**
 * @file transport.cc
 * @brief Implements loopback discovery and WebSocket transport with CivetWeb.
 */

#include "transport.h"

#include <civetweb.h>

#include <array>
#include <random>
#include <stdexcept>
#include <utility>

namespace XOS::Interpreter::Inspector {
namespace {

#if XOS_INTERPRETER_HAS_QUICKJS
/**
 * @brief Human-readable engine name exposed by the discovery endpoint.
 */
constexpr std::string_view kTargetName = "QuickJS Interpreter";
#else
/**
 * @brief Human-readable engine name exposed by the discovery endpoint.
 */
constexpr std::string_view kTargetName = "V8 Interpreter";
#endif

/**
 * @brief Maximum queued protocol data per attached client, in bytes.
 */
constexpr std::size_t kMaxPendingBytes = 8 * 1024 * 1024;

/**
 * @brief Maximum queued protocol messages, including empty frames.
 */
constexpr std::size_t kMaxPendingMessages = 1024;

/**
 * @brief Initializes the optional HTTP/WebSocket library once per process.
 */
class Library final {
public:

    /**
     * @brief Enable CivetWeb WebSocket support.
     */
    Library() {
        if ((mg_init_library(MG_FEATURES_WEBSOCKET) & MG_FEATURES_WEBSOCKET) == 0) {
            throw std::runtime_error("CivetWeb was built without WebSocket support");
        }
    }

    /**
     * @brief Release CivetWeb's process resources after the last server has stopped.
     */
    ~Library() {
        mg_exit_library();
    }
};

/**
 * @brief Generate a distinct target identifier for the discovery and upgrade paths.
 * @return Target path with a 128-bit identifier.
 */
std::string MakeTargetPath() {
    /**
     * @brief Nibble encoding and entropy source for the target identifier.
     */
    constexpr std::string_view kHex = "0123456789abcdef";
    std::random_device         random;
    std::string                path = "/devtools/page/";
    for (int index = 0; index < 32; ++index) {
        path.push_back(kHex[random() & 15u]);
    }
    return path;
}

/**
 * @brief Read a header value while its connection is valid.
 * @param connection HTTP connection owned by CivetWeb.
 * @param name Header name.
 * @return Borrowed value, empty when absent.
 */
std::string_view Header(const mg_connection* connection, const char* name) {
    /**
     * @brief CivetWeb-owned header string.
     */
    const auto* value = mg_get_header(connection, name);
    return value ? std::string_view(value) : std::string_view{};
}

/**
 * @brief Respond with JSON and close the HTTP request.
 * @param connection HTTP connection owned by CivetWeb.
 * @param body JSON response borrowed until the write returns.
 */
void WriteJson(mg_connection* connection, std::string_view body) {
    mg_printf(
        connection,
        "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=UTF-8\r\n"
        "Cache-Control: no-store\r\nContent-Security-Policy: frame-ancestors 'none'\r\n"
        "Connection: close\r\nContent-Length: %zu\r\n\r\n",
        body.size());
    mg_write(connection, body.data(), body.size());
}

}  // namespace

/**
 * @brief Start the loopback listener and assign discovery and transport routes.
 * @param port Requested port, or zero for an automatically selected port.
 */
Transport::Transport(std::uint16_t port) : path_(MakeTargetPath()) {
    /**
     * @brief Process-wide library lifetime and address owned through mg_start.
     */
    static const Library library;
    const auto           address   = "127.0.0.1:" + std::to_string(port);
    const char*          options[] = {
        "listening_ports",
        address.c_str(),
        "num_threads",
        "3",
        "request_timeout_ms",
        "2000",
        "websocket_timeout_ms",
        "2000",
        "enable_websocket_ping_pong",
        "yes",
        "enable_keep_alive",
        "no",
        nullptr};
    server_ = mg_start(nullptr, nullptr, options);
    if (!server_) {
        throw std::runtime_error("could not start Inspector loopback listener");
    }

    /**
     * @brief Actual address, including the port selected for a zero request.
     */
    mg_server_port bound{};
    if (mg_get_server_ports(server_, 1, &bound) != 1 || bound.port <= 0) {
        mg_stop(server_);
        throw std::runtime_error("could not read Inspector listening port");
    }
    port_ = static_cast<std::uint16_t>(bound.port);
    mg_set_request_handler(server_, "/", Request, this);
    mg_set_websocket_handler(server_, path_.c_str(), Connect, Ready, Data, Close, this);
    try {
        writer_ = std::jthread([this](std::stop_token stop) { WriteLoop(stop); });
    } catch (...) {
        mg_stop(server_);
        throw;
    }
}

/**
 * @brief Stop network workers and release their sockets.
 */
Transport::~Transport() {
    {
        /**
         * @brief Lets the writer finish responses queued just before the script returned.
         */
        std::unique_lock lock(mutex_);
        ready_.wait_for(
            lock, std::chrono::milliseconds(100), [&] { return outgoing_.empty() && !writing_; });
        // Update the stop predicate under the same mutex used by the writer's wait.
        writer_.request_stop();
    }
    ready_.notify_all();
    mg_stop(server_);
    writer_.join();
}

/**
 * @brief Get the actual port bound by CivetWeb.
 * @return Loopback TCP port.
 */
std::uint16_t Transport::GetPort() const noexcept {
    return port_;
}

/**
 * @brief Build the advertised WebSocket URL.
 * @return The target's loopback endpoint.
 */
std::string Transport::GetWebSocketUrl() const {
    return "ws://127.0.0.1:" + std::to_string(port_) + path_;
}

/**
 * @brief Read the active connection generation.
 * @return Zero or the current client's generation.
 */
std::uint64_t Transport::GetClient() const {
    /**
     * @brief Protects the connection state updated by network workers.
     */
    std::lock_guard lock(mutex_);
    return client_;
}

/**
 * @brief Remove the next input message for the specified client.
 * @param client Expected connection generation.
 * @return Owned UTF-8 message, or empty if none is ready.
 */
std::optional<std::string> Transport::TakeMessage(std::uint64_t client) {
    /**
     * @brief Protects the queue while moving its front entry to the interpreter.
     */
    std::lock_guard lock(mutex_);
    if (client != client_ || messages_.empty()) {
        return std::nullopt;
    }
    auto message = std::move(messages_.front());
    messages_.pop_front();
    queued_bytes_ -= message.size();
    return message;
}

/**
 * @brief Wait for a new message, disconnect or replacement client.
 * @param client Expected connection generation.
 * @param deadline Maximum blocking time.
 */
void Transport::Wait(std::uint64_t client, std::chrono::steady_clock::time_point deadline) {
    /**
     * @brief Releases the transport mutex during the wait.
     */
    std::unique_lock lock(mutex_);
    ready_.wait_until(lock, deadline, [&] { return client != client_ || !messages_.empty(); });
}

/**
 * @brief Enqueue protocol output without performing network I/O on the interpreter thread.
 * @param client Expected connection generation.
 * @param message UTF-8 data copied into the output queue.
 */
void Transport::Send(std::uint64_t client, std::string_view message) {
    /**
     * @brief Guards the output queue, independently of any blocked socket writes.
     */
    std::lock_guard lock(mutex_);
    if (client == 0 || client != client_) {
        return;
    }
    if (outgoing_.size() == kMaxPendingMessages ||
        message.size() > kMaxPendingBytes - outgoing_bytes_) {
        client_ = 0;
        outgoing_.clear();
        outgoing_bytes_ = 0;
    } else {
        outgoing_.emplace_back(message);
        outgoing_bytes_ += message.size();
    }
    ready_.notify_all();
}

/**
 * @brief Send protocol responses on a dedicated network writer.
 * @param stop Requested when the server is closing.
 */
void Transport::WriteLoop(std::stop_token stop) {
    while (!stop.stop_requested()) {
        /**
         * @brief Connection epoch and one message removed from the shared queue.
         */
        std::uint64_t client = 0;
        std::string   message;
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock, [&] { return stop.stop_requested() || !outgoing_.empty(); });
            if (stop.stop_requested()) {
                return;
            }
            client  = client_;
            message = std::move(outgoing_.front());
            outgoing_.pop_front();
            outgoing_bytes_ -= message.size();
            writing_ = true;
        }

        /**
         * @brief Keeps socket ownership stable across a potentially blocking network write.
         */
        std::lock_guard socketLock(socket_mutex_);
        mg_connection*  connection = nullptr;
        {
            std::lock_guard lock(mutex_);
            if (client != 0 && client == client_) {
                connection = socket_;
            }
        }

        /**
         * @brief Whether the client disconnected during the socket write.
         */
        const bool failed =
            connection &&
            mg_websocket_write(
                connection, MG_WEBSOCKET_OPCODE_TEXT, message.data(), message.size()) <= 0;
        {
            std::lock_guard lock(mutex_);
            if (failed) {
                client_ = 0;
                outgoing_.clear();
                outgoing_bytes_ = 0;
            }
            writing_ = false;
        }
        ready_.notify_all();
    }
}

/**
 * @brief Accept loopback authority and trusted Chrome DevTools browser origins.
 * @param connection Incoming connection.
 * @return True for permitted request headers.
 */
bool Transport::Accepts(const mg_connection* connection) const {
    /**
     * @brief HTTP authority and optional browser-supplied origin.
     */
    const auto host   = Header(connection, "Host");
    const auto origin = Header(connection, "Origin");
    const auto suffix = ":" + std::to_string(port_);
    return (host == "127.0.0.1" || host == "localhost" || host == "127.0.0.1" + suffix ||
            host == "localhost" + suffix) &&
           (origin.empty() || origin == "devtools://devtools" ||
            origin == "chrome-devtools://devtools" || origin == "chrome://inspect" ||
            origin == "https://chrome-devtools-frontend.appspot.com");
}

/**
 * @brief Respond to Chrome's local target discovery requests.
 * @param connection HTTP request and response stream.
 * @param state Borrowed transport.
 * @return HTTP response status.
 */
int Transport::Request(mg_connection* connection, void* state) {
    /**
     * @brief Registered transport and incoming routing information.
     */
    const auto& transport = *static_cast<Transport*>(state);
    const auto* request   = mg_get_request_info(connection);
    try {
        if (!transport.Accepts(connection)) {
            mg_send_http_error(
                connection, 403, "%s", "Inspector requires a loopback DevTools client");
            return 403;
        }
        if (std::string_view(request->request_method) != "GET") {
            mg_send_http_error(connection, 405, "%s", "Inspector discovery only supports GET");
            return 405;
        }

        /**
         * @brief Route and URLs consumed by chrome://inspect.
         */
        const std::string_view path(request->local_uri);
        if (path == "/json" || path == "/json/list") {
            const auto websocket = transport.GetWebSocketUrl();
            const auto frontend =
                "devtools://devtools/bundled/js_app.html?v8only=true&ws=" + websocket.substr(5);
            WriteJson(
                connection,
                "[{\"id\":\"" + transport.path_.substr(15) + "\",\"type\":\"node\",\"title\":\"" +
                    std::string(kTargetName) + "\",\"description\":\"" + std::string(kTargetName) +
                    "\","
                    "\"url\":\"\",\"devtoolsFrontendUrl\":\"" +
                    frontend + "\",\"webSocketDebuggerUrl\":\"" + websocket + "\"}]");
            return 200;
        }
        if (path == "/json/version") {
            WriteJson(
                connection,
                "{\"Browser\":\"" + std::string(kTargetName) + "\",\"Protocol-Version\":\"1.3\"}");
            return 200;
        }
        mg_send_http_error(connection, 404, "%s", "Unknown Inspector endpoint");
        return 404;
    } catch (...) {
        mg_send_http_error(connection, 500, "%s", "Inspector discovery failed");
        return 500;
    }
}

/**
 * @brief Reserve the WebSocket client slot after validating the upgrade request.
 * @param connection Candidate connection.
 * @param state Borrowed transport.
 * @return Zero if accepted.
 */
int Transport::Connect(const mg_connection* connection, void* state) {
    /**
     * @brief Registered transport.
     */
    auto& transport = *static_cast<Transport*>(state);
    try {
        if (!transport.Accepts(connection) ||
            std::string_view(mg_get_request_info(connection)->local_uri) != transport.path_) {
            return 1;
        }

        /**
         * @brief Protects the single WebSocket reservation during concurrent upgrades.
         */
        std::lock_guard lock(transport.mutex_);
        return transport.socket_ ? 1 : 0;
    } catch (...) {
        return 1;
    }
}

/**
 * @brief Notify the interpreter after the WebSocket upgrade completes.
 * @param connection Newly active socket.
 * @param state Borrowed transport.
 */
void Transport::Ready(mg_connection* connection, void* state) {
    /**
     * @brief Registered transport and lock protecting the published socket.
     */
    auto&            transport = *static_cast<Transport*>(state);
    std::scoped_lock lock(transport.socket_mutex_, transport.mutex_);
    if (!transport.socket_) {
        transport.socket_ = connection;
        transport.client_ = ++transport.sequence_;
        transport.ready_.notify_all();
    }
}

/**
 * @brief Enqueue a complete WebSocket text message or retain its initial fragment.
 * @param connection Active socket.
 * @param bits Opcode and final fragment bit.
 * @param data Text payload borrowed from CivetWeb.
 * @param size Byte count of the fragment.
 * @param state Borrowed transport.
 * @return One to keep the connection open.
 */
int Transport::Data(
    mg_connection* connection,
    int            bits,
    char*          data,
    std::size_t    size,
    void*          state) {
    /**
     * @brief Registered transport and decoded WebSocket header fields.
     */
    auto&      transport = *static_cast<Transport*>(state);
    const int  opcode    = bits & 0x0f;
    const bool last      = (bits & 0x80) != 0;
    if (opcode == MG_WEBSOCKET_OPCODE_PING || opcode == MG_WEBSOCKET_OPCODE_PONG) {
        return 1;
    }
    try {
        /**
         * @brief Keeps message assembly and queue accounting consistent with disconnects.
         */
        std::lock_guard lock(transport.mutex_);
        if (transport.client_ == 0 || transport.socket_ != connection ||
            opcode != (transport.fragmented_ ? MG_WEBSOCKET_OPCODE_CONTINUATION
                                             : MG_WEBSOCKET_OPCODE_TEXT) ||
            transport.messages_.size() == kMaxPendingMessages ||
            size > kMaxPendingBytes - transport.queued_bytes_ - transport.fragment_.size()) {
            return 0;
        }
        if (size != 0) {
            transport.fragment_.append(data, size);
        }
        transport.fragmented_ = !last;
        if (last) {
            transport.messages_.push_back(std::move(transport.fragment_));
            transport.fragment_.clear();
            transport.queued_bytes_ += transport.messages_.back().size();
            transport.ready_.notify_all();
        }
        return 1;
    } catch (...) {
        return 0;
    }
}

/**
 * @brief Drop transport state associated with a closed WebSocket.
 * @param connection Socket closing on a CivetWeb worker.
 * @param state Borrowed transport.
 */
void Transport::Close(const mg_connection* connection, void* state) {
    /**
     * @brief Registered transport and lock protecting the client slot.
     */
    auto&            transport = *static_cast<Transport*>(state);
    std::scoped_lock lock(transport.socket_mutex_, transport.mutex_);
    if (transport.socket_ == connection) {
        transport.socket_ = nullptr;
        transport.client_ = 0;
        transport.messages_.clear();
        transport.queued_bytes_ = 0;
        transport.outgoing_.clear();
        transport.outgoing_bytes_ = 0;
        transport.fragment_.clear();
        transport.fragmented_ = false;
        transport.ready_.notify_all();
    }
}

}  // namespace XOS::Interpreter::Inspector

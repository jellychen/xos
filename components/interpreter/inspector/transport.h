/**
 * @file transport.h
 * @brief Carries inspector messages between a local WebSocket and the interpreter thread.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_TRANSPORT_H
#define COMPONENTS_INTERPRETER_INSPECTOR_TRANSPORT_H

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

struct mg_connection;
struct mg_context;

namespace XOS::Interpreter::Inspector {

/**
 * @brief Hosts HTTP discovery and buffers WebSocket messages for one DevTools connection.
 */
class Transport final {
public:

    /**
     * @brief Start the local server and register discovery and WebSocket handlers.
     * @param port Requested loopback port, or zero for automatic selection.
     */
    explicit Transport(std::uint16_t port);

    /**
     * @brief Close sockets and join the server workers before destroying shared state.
     */
    ~Transport();

    /**
     * @brief Read the bound inspection port.
     * @return Effective local port.
     */
    [[nodiscard]] std::uint16_t GetPort() const noexcept;

    /**
     * @brief Read the target's WebSocket address.
     * @return Full loopback WebSocket URL.
     */
    [[nodiscard]] std::string GetWebSocketUrl() const;

    /**
     * @brief Read the current connection identity.
     * @return Nonzero generation for a connected client, or zero when disconnected.
     */
    [[nodiscard]] std::uint64_t GetClient() const;

    /**
     * @brief Move one queued message to the interpreter thread.
     * @param client Expected connection generation.
     * @return Next message, or empty if the queue has no messages for this client.
     */
    [[nodiscard]] std::optional<std::string> TakeMessage(std::uint64_t client);

    /**
     * @brief Wait until a message or connection change is detected.
     * @param client Connection generation known to the interpreter thread.
     * @param deadline Latest time to return.
     */
    void Wait(std::uint64_t client, std::chrono::steady_clock::time_point deadline);

    /**
     * @brief Send a V8 protocol message to the current client.
     * @param client Expected connection generation.
     * @param message UTF-8 protocol message borrowed during the send.
     */
    void Send(std::uint64_t client, std::string_view message);

private:

    /**
     * @brief Serve discovery and reject unknown HTTP resources.
     * @param connection CivetWeb HTTP connection.
     * @param state Borrowed transport.
     * @return Status handled by the HTTP callback.
     */
    static int Request(mg_connection* connection, void* state);

    /**
     * @brief Validate the WebSocket handshake and reserve the single client slot.
     * @param connection Incoming WebSocket connection.
     * @param state Borrowed transport.
     * @return Zero to accept the handshake, one to reject it.
     */
    static int Connect(const mg_connection* connection, void* state);

    /**
     * @brief Publish the upgraded WebSocket connection to the interpreter thread.
     * @param connection Connected WebSocket.
     * @param state Borrowed transport.
     */
    static void Ready(mg_connection* connection, void* state);

    /**
     * @brief Assemble a protocol message and enqueue it on a server worker.
     * @param connection Connected WebSocket.
     * @param bits WebSocket opcode and final-fragment bit.
     * @param data Frame data borrowed for the callback.
     * @param size Payload bytes.
     * @param state Borrowed transport.
     * @return One to continue or zero to close the connection.
     */
    static int Data(mg_connection* connection, int bits, char* data, std::size_t size, void* state);

    /**
     * @brief Invalidate the socket and discard messages from the disconnected client.
     * @param connection Closed WebSocket.
     * @param state Borrowed transport.
     */
    static void Close(const mg_connection* connection, void* state);

    /**
     * @brief Validate the Host and browser Origin.
     * @param connection Incoming HTTP connection.
     * @return True for accepted loopback requests.
     */
    [[nodiscard]] bool Accepts(const mg_connection* connection) const;

    /**
     * @brief Write queued inspector responses without blocking the interpreter thread.
     * @param stop Stop token requested when closing the server.
     */
    void WriteLoop(std::stop_token stop);

    /** @brief Server context owned until Stop joins its network workers. */
    mg_context* server_ = nullptr;

    /** @brief Loopback TCP port reported by CivetWeb. */
    std::uint16_t port_ = 0;

    /** @brief Unique path for this inspection target. */
    std::string path_;

    /** @brief Guards connection identity and the input queue. */
    mutable std::mutex mutex_;

    /** @brief Wakes the interpreter when protocol messages or state changes arrive. */
    std::condition_variable ready_;

    /** @brief Keeps the socket alive across a network write and connection teardown. */
    std::mutex socket_mutex_;

    /** @brief Upgraded WebSocket valid until its close handler runs. */
    mg_connection* socket_ = nullptr;

    /** @brief Current connection generation, zero if inactive. */
    std::uint64_t client_ = 0;

    /** @brief Increasing generation used to distinguish reconnects. */
    std::uint64_t sequence_ = 0;

    /** @brief Fully assembled input messages in arrival order. */
    std::deque<std::string> messages_;

    /** @brief Total bytes retained by the pending message queue. */
    std::size_t queued_bytes_ = 0;

    /** @brief Protocol responses waiting to be written by the network writer. */
    std::deque<std::string> outgoing_;

    /** @brief Bytes in the pending output queue for the current client. */
    std::size_t outgoing_bytes_ = 0;

    /** @brief True while the writer is handling a message removed from the output queue. */
    bool writing_ = false;

    /** @brief Network writer that never enters V8. */
    std::jthread writer_;

    /** @brief Partial WebSocket message being assembled by the current connection. */
    std::string fragment_;

    /** @brief True while awaiting continuation frames for a text message. */
    bool fragmented_ = false;
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_TRANSPORT_H

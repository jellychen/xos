/**
 * @file ipc-tests.cc
 * @brief Exercises the local transport across independent processes and failure paths.
 */

#include <ipc/ipc.h>

#include <common/functional/scope-exit.h>
#include <common/process/process.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

#if !defined(_WIN32)
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace {

using XOS::Common::Deadline;
using XOS::Common::Process;
using XOS::Common::ScopeExit;
using namespace XOS::Ipc;
using namespace std::chrono_literals;

/**
 * @brief Test patterns for requests, replies and transfer confirmation.
 */
constexpr std::array<std::uint8_t, 4> kRequest{0, 1, 128, 255};
constexpr std::array<std::uint8_t, 2> kReply{42, 0};
constexpr std::array<std::uint8_t, 1> kConfirmed{1};

/**
 * @brief Reports a failed condition even in release mode.
 * @param condition Expected condition.
 * @param message Diagnostic on failure.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks portable diagnostics on native and unsupported backends.
 */
void TestErrorClassification() {
    using std::errc;
    constexpr std::pair<errc, ErrorKind> kCases[] = {
        {       errc::operation_not_supported,       ErrorKind::UNSUPPORTED},
        {             errc::filename_too_long,   ErrorKind::INVALID_ADDRESS},
        {       errc::operation_not_permitted,     ErrorKind::ACCESS_DENIED},
        {                errc::address_in_use,    ErrorKind::ADDRESS_IN_USE},
        {     errc::no_such_file_or_directory,         ErrorKind::NOT_READY},
        {errc::resource_unavailable_try_again,         ErrorKind::NOT_READY},
        {                     errc::timed_out,         ErrorKind::TIMED_OUT},
        {              errc::connection_reset,      ErrorKind::DISCONNECTED},
        {                   errc::broken_pipe,      ErrorKind::DISCONNECTED},
        {                  errc::message_size, ErrorKind::MESSAGE_TOO_LARGE},
        {                      errc::io_error,      ErrorKind::SYSTEM_ERROR},
    };
    Require(ClassifyError({}) == ErrorKind::NONE, "success classified as an error");
    for (const auto& [condition, category] : kCases) {
        const auto error = std::make_error_code(condition);
        Require(ClassifyError(error) == category, "unexpected error category");
        Require(!DescribeError(error).empty(), "missing diagnostic");
    }
    Require(
        IsRetryableConnectError(std::make_error_code(errc::connection_reset)),
        "connection reset can be retried during connect");
    Require(
        !IsRetryableConnectError(std::make_error_code(errc::permission_denied)),
        "access denied should stop connecting");
}

/**
 * @brief Preserves the scenario name when an IPC regression reports a transport error.
 * @param name Scenario label.
 * @param test Operation that exercises the scenario.
 */
template <class Test>
void RunCase(std::string_view name, const Test& test) {
    try {
        test();
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(name) + ": " + error.what());
    }
}

/**
 * @brief Takes the value from a successful operation.
 * @param result Owned result from an operation.
 * @return Owned payload, or no value for void.
 * @throws std::runtime_error If the operation failed.
 */
template <class T>
T Take(Result<T> result) {
    if (!result) {
        throw std::runtime_error(result.GetError().message());
    }
    return std::move(result).GetValue();
}

/**
 * @brief Compares a received message with the expected sequence.
 * @param channel Connected channel.
 * @param expected Expected payload.
 */
void ExpectMessage(Channel& channel, std::span<const std::uint8_t> expected) {
    const auto received = Take(channel.Receive(Deadline::After(5s)));
    Require(std::ranges::equal(received, expected), "unexpected IPC payload");
}

/**
 * @brief Runs the child half of the exchange or leaves a crashed endpoint.
 * @param mode Child behavior requested by the parent.
 * @param endpoint Address used for the test.
 * @return Zero after a successful exchange.
 */
int Child(std::string_view mode, const Endpoint& endpoint) {
    if (mode == "--crash-listener") {
        auto listener = Take(Listener::Bind(endpoint));
        std::_Exit(0);
    }
    Require(mode == "--client", "unknown child test mode");
    auto client = Take(Channel::ConnectWhenReady(endpoint, Deadline::After(5s)));
    Take(client.Send(kRequest, Deadline::After(5s)));
    ExpectMessage(client, kReply);
    Take(client.Send(kConfirmed, Deadline::After(5s)));
    return 0;
}

/**
 * @brief Verifies public behavior with distinct process handles.
 * @param executable This test binary.
 * @param endpoint Dedicated address shared with the child.
 */
void TestProcesses(const std::filesystem::path& executable, const Endpoint& endpoint) {
    const auto                            directory = endpoint.directory_.string();
    const std::array<std::string_view, 3> arguments{"--client", directory, endpoint.name_};

    // Start the client before binding so the retry path has a real startup race to handle.
    auto            child = Take(Process::Launch(executable, arguments));
    const ScopeExit stopChild([&]() noexcept {
        static_cast<void>(child.Terminate());
        static_cast<void>(child.WaitUntil(Deadline::After(2s)));
    });
    auto            listener  = Take(Listener::Bind(endpoint));
    const auto      duplicate = Listener::Bind(endpoint);
    Require(!duplicate && duplicate.GetError() == std::errc::address_in_use, "duplicate bind");
    auto channel = Take(listener.Accept(Deadline::After(5s)));
    listener.Close();
    ExpectMessage(channel, kRequest);
    Take(channel.Send(kReply, Deadline::After(5s)));
    ExpectMessage(channel, kConfirmed);
    const auto status = Take(child.WaitUntil(Deadline::After(5s)));
    Require(status.kind_ == Process::ExitKind::EXITED && status.code_ == 0, "client failed");
}

/**
 * @brief Demonstrates that the address can be reclaimed after process exit without cleanup.
 * @param executable This test binary.
 * @param endpoint Dedicated address to bind twice.
 */
void TestCrashRecovery(const std::filesystem::path& executable, const Endpoint& endpoint) {
    const auto                            directory = endpoint.directory_.string();
    const std::array<std::string_view, 3> arguments{"--crash-listener", directory, endpoint.name_};
    auto                                  child = Take(Process::Launch(executable, arguments));
    const ScopeExit                       stopChild([&]() noexcept {
        static_cast<void>(child.Terminate());
        static_cast<void>(child.WaitUntil(Deadline::After(2s)));
    });
    const auto                            status = Take(child.WaitUntil(Deadline::After(5s)));
    Require(status.kind_ == Process::ExitKind::EXITED && status.code_ == 0, "bind child failed");
    auto listener = Take(Listener::Bind(endpoint));
    auto client   = Take(Channel::Connect(endpoint, Deadline::After(5s)));
    auto server   = Take(listener.Accept(Deadline::After(5s)));
    Take(client.Send(kRequest, Deadline::After(5s)));
    ExpectMessage(server, kRequest);
}

/**
 * @brief Exercises name-only setup across processes and the default text operations.
 * @param executable This test binary.
 * @param name Application-qualified name reserved for this test.
 */
void TestNamedEndpoint(const std::filesystem::path& executable, const std::string& name) {
    const auto endpoint = Endpoint::Named(name);
#if !defined(_WIN32)
    const auto directory = std::filesystem::path("/tmp") / ("xos-ipc-" + std::to_string(geteuid()));
    const auto lockFile  = directory / (name + ".sock.lock");
    const ScopeExit cleanup([&]() noexcept {
        // The namespace may contain other live applications. Remove only this test's held name.
        std::error_code ignored;
        std::filesystem::remove(lockFile, ignored);
    });
#endif
    const auto unpublished = Channel::Connect(endpoint, Deadline::After(1s));
    Require(!unpublished, "named endpoint was already published");
    if (!IsRetryableConnectError(unpublished.GetError())) {
        throw std::system_error(unpublished.GetError(), "probe unpublished named endpoint");
    }
    TestProcesses(executable, endpoint);

    auto listener = Take(Listener::Bind(endpoint));
    auto client   = Take(Channel::ConnectWhenReady(Endpoint::Named(name)));
    auto peer     = Take(listener.Accept());

    constexpr std::string_view kText{"x\0\xe4\xb8\xad", 5};
    Take(client.SendText(kText));
    Require(Take(peer.ReceiveText()) == kText, "text payload changed");
    Take(peer.SendText({}));
    Require(Take(client.ReceiveText()).empty(), "empty text payload changed");
    const std::string oversized(kMaxMessageSize + 1, 'x');
    const auto        rejected = client.SendText(oversized);
    Require(
        !rejected && rejected.GetError() == std::errc::message_size && client.IsOpen(),
        "oversized text disturbed the connection");
    Take(client.Send(kRequest, Deadline::After(5s)));
    ExpectMessage(peer, kRequest);
}

/**
 * @brief Verifies bounded operations, connection lifetime and message size edge cases.
 * @param endpoint Dedicated test address.
 */
void TestFrames(const Endpoint& endpoint) {
    auto       listener = Take(Listener::Bind(endpoint));
    const auto idle     = listener.Accept(Deadline::After(20ms));
    Require(!idle && idle.GetError() == std::errc::timed_out, "idle accept did not time out");

    auto                            client = Take(Channel::Connect(endpoint, Deadline::After(5s)));
    auto                            server = Take(listener.Accept(Deadline::After(5s)));
    const std::vector<std::uint8_t> oversized(kMaxMessageSize + 1, 1);
    const auto                      rejected = client.Send(oversized, Deadline::After(5s));
    Require(!rejected && rejected.GetError() == std::errc::message_size, "oversize send accepted");

    Take(client.Send({}, Deadline::After(5s)));
    ExpectMessage(server, {});

    // The following frames can arrive in one native read. An expired operation must not
    // discard the next frame from the lookahead buffer.
    Take(client.Send(kRequest, Deadline::After(5s)));
    Take(client.Send(kReply, Deadline::After(5s)));
    ExpectMessage(server, kRequest);
    std::vector<std::uint8_t> unchanged(3, 42);
    const auto                skippedRead = server.ReceiveInto(unchanged, Deadline::After(0ms));
    Require(
        !skippedRead && skippedRead.GetError() == std::errc::timed_out && unchanged.empty() &&
            server.IsOpen(),
        "expired read destroyed the channel or left stale output");
    const auto skippedWrite = client.Send(kRequest, Deadline::After(0ms));
    Require(
        !skippedWrite && skippedWrite.GetError() == std::errc::timed_out && client.IsOpen(),
        "expired write destroyed the channel");
    ExpectMessage(server, kReply);
    Take(client.Send(kConfirmed, Deadline::After(5s)));
    ExpectMessage(server, kConfirmed);
    std::vector<std::uint8_t> largest(kMaxMessageSize, 42);
    std::jthread              sender([&] {
        if (!client.Send(largest, Deadline::After(5s))) {
            client.Close();
        }
    });
    ExpectMessage(server, largest);
    sender.join();

    const auto timedOut = server.Receive(Deadline::After(20ms));
    Require(
        !timedOut && timedOut.GetError() == std::errc::timed_out, "idle receive did not time out");
    const auto closed = server.Receive(Deadline::After(5s));
    Require(
        !closed && closed.GetError() == std::errc::not_connected && !server.IsOpen(),
        "failed receive left channel open");
    client.Close();

    auto next = Take(Channel::Connect(endpoint, Deadline::After(5s)));
    auto peer = Take(listener.Accept(Deadline::After(5s)));
    next.Close();
    const auto disconnected = peer.Receive(Deadline::After(5s));
    Require(
        !disconnected && disconnected.GetError() == std::errc::connection_reset,
        "peer exit not observed");
}

/**
 * @brief Checks that bounded retries recover a late listener and preserve terminal errors.
 * @param endpoint Dedicated test address.
 */
void TestWaitForListener(const Endpoint& endpoint) {
    const auto expired = Channel::ConnectWhenReady(endpoint, Deadline::After(20ms));
    Require(
        !expired && expired.GetError() == std::errc::timed_out,
        "missing listener did not time out");
    const Endpoint invalid{endpoint.directory_, "../invalid"};
    const auto     invalidConnection = Channel::ConnectWhenReady(invalid, Deadline::After(1s));
    Require(
        !invalidConnection && invalidConnection.GetError() == std::errc::invalid_argument,
        "invalid address was retried");

    const auto         deadline = Deadline::After(3s);
    std::exception_ptr workerError;
    std::jthread       worker([&] {
        try {
            std::this_thread::sleep_for(40ms);
            auto listener = Take(Listener::Bind(endpoint));
            auto channel  = Take(listener.Accept(deadline));
            ExpectMessage(channel, kRequest);
            Take(channel.Send(kReply, deadline));
            static_cast<void>(channel.Receive(deadline));
        } catch (...) {
            workerError = std::current_exception();
        }
    });
    auto               channel = Take(Channel::ConnectWhenReady(endpoint, deadline));
    Take(channel.Send(kRequest, deadline));
    ExpectMessage(channel, kReply);
    channel.Close();
    worker.join();
    if (workerError) {
        std::rethrow_exception(workerError);
    }
}

/**
 * @brief Exercises mixed frame sizes across a transport's buffering boundary.
 * @param endpoint Dedicated test address.
 */
void TestBackpressure(const Endpoint& endpoint) {
    constexpr std::array<std::size_t, 6> kSizes{0, 32, 252, 253, 4096, kMaxMessageSize};
    constexpr std::size_t                kFrames  = kSizes.size() * 16;
    const auto                           deadline = Deadline::After(5s);
    auto                                 listener = Take(Listener::Bind(endpoint));
    auto                                 client   = Take(Channel::Connect(endpoint, deadline));
    auto                                 server   = Take(listener.Accept(deadline));
    std::exception_ptr                   sendError;
    std::jthread                         sender([&] {
        try {
            std::vector<std::uint8_t> message(kMaxMessageSize);
            for (std::size_t index = 0; index < kFrames; ++index) {
                std::fill(message.begin(), message.end(), static_cast<std::uint8_t>(index));
                Take(
                    client.Send(std::span(message).first(kSizes[index % kSizes.size()]), deadline));
            }
        } catch (...) {
            sendError = std::current_exception();
            client.Close();
        }
    });

    std::vector<std::uint8_t> buffer(kMaxMessageSize);
    const auto                initialCapacity = buffer.capacity();
    for (std::size_t index = 0; index < kFrames; ++index) {
        Take(server.ReceiveInto(buffer, deadline));
        Require(buffer.size() == kSizes[index % kSizes.size()], "mixed frame size mismatch");
        Require(buffer.capacity() == initialCapacity, "receive storage was not retained");
        Require(
            std::ranges::all_of(buffer, [&](std::uint8_t byte) { return byte == index; }),
            "mixed frame payload mismatch");
    }
    sender.join();
    if (sendError) {
        std::rethrow_exception(sendError);
    }
    client.Close();
    const auto disconnected = server.ReceiveInto(buffer, deadline);
    Require(
        !disconnected && disconnected.GetError() == std::errc::connection_reset,
        "receive into did not report peer exit");
    Require(
        buffer.empty() && buffer.capacity() == initialCapacity,
        "receive into exposed stale bytes or discarded reusable storage");
}

/**
 * @brief Ensures a stalled receiver cannot leave a partially written stream reusable.
 * @param endpoint Dedicated test address.
 */
void TestStalledReceiver(const Endpoint& endpoint) {
    auto                            listener = Take(Listener::Bind(endpoint));
    auto                            sender  = Take(Channel::Connect(endpoint, Deadline::After(5s)));
    auto                            stalled = Take(listener.Accept(Deadline::After(5s)));
    const std::vector<std::uint8_t> message(kMaxMessageSize, 42);
    constexpr int                   kMaxQueuedFrames = 64;
    for (int index = 0; index < kMaxQueuedFrames && sender.IsOpen(); ++index) {
        // Give each frame a fresh budget so the test hits transport backpressure.
        const auto sent = sender.Send(message, Deadline::After(100ms));
        if (!sent) {
            Require(
                sent.GetError() == std::errc::timed_out, "stalled send returned the wrong error");
            Require(!sender.IsOpen(), "a timed-out transfer left its stream open");
        }
    }
    Require(!sender.IsOpen(), "stalled receiver did not fill the native buffer");
    stalled.Close();

    auto next = Take(Channel::Connect(endpoint, Deadline::After(5s)));
    auto peer = Take(listener.Accept(Deadline::After(5s)));
    Take(next.Send(kRequest, Deadline::After(5s)));
    ExpectMessage(peer, kRequest);
}

/**
 * @brief Verifies that an abandoned client cannot prevent accepting the next one.
 * @param endpoint Dedicated test address.
 */
void TestAbandonedClient(const Endpoint& endpoint) {
    const auto deadline = Deadline::After(5s);
    auto       listener = Take(Listener::Bind(endpoint));
    Take(Channel::Connect(endpoint, deadline)).Close();

    std::exception_ptr sendError;
    std::jthread       sender([&] {
        try {
            auto client = Take(Channel::ConnectWhenReady(endpoint, Deadline::After(5s)));
            Take(client.Send(kRequest, deadline));
            ExpectMessage(client, kReply);
        } catch (...) {
            sendError = std::current_exception();
        }
    });

    bool delivered = false;
    // A stream socket can accept the already-closed connection and observe its EOF on read.
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto       channel = Take(listener.Accept(deadline));
        const auto message = channel.Receive(deadline);
        if (!message && message.GetError() == std::errc::connection_reset) {
            continue;
        }
        const auto payload = Take(message);
        Require(std::ranges::equal(payload, kRequest), "replacement client payload mismatch");
        Take(channel.Send(kReply, deadline));
        static_cast<void>(channel.Receive(deadline));
        delivered = true;
        break;
    }
    sender.join();
    if (sendError) {
        std::rethrow_exception(sendError);
    }
    Require(delivered, "abandoned client prevented recovery");
}

/**
 * @brief Verifies input validation before opening native resources.
 * @param endpoint Endpoint whose runtime directory is already valid.
 */
void TestInvalidName(const Endpoint& endpoint) {
    const Endpoint bad{endpoint.directory_, "../escape"};
    const auto     listener = Listener::Bind(bad);
    Require(
        !listener && listener.GetError() == std::errc::invalid_argument, "invalid name accepted");
}

#if !defined(_WIN32)
/**
 * @brief Exercises the exact wire format with a native client independent of the IPC codec.
 * @param endpoint Address dedicated to malformed and split frame tests.
 */
void TestWireFormat(const Endpoint& endpoint) {
    const auto path = endpoint.directory_ / (endpoint.name_ + ".sock");

    // A filesystem collision must never be removed as if it was an abandoned socket.
    std::ofstream(path) << "keep";
    const auto clash = Listener::Bind(endpoint);
    Require(!clash && clash.GetError() == std::errc::address_in_use, "regular file overwritten");
    Require(std::filesystem::is_regular_file(path), "collision was removed");
    std::filesystem::remove(path);

    auto        listener = Take(Listener::Bind(endpoint));
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    Require(path.native().size() < sizeof(address.sun_path), "test socket address too long");
    std::memcpy(address.sun_path, path.c_str(), path.native().size() + 1);
#if defined(__APPLE__)
    address.sun_len = sizeof(address);
#endif
    const auto open = [&] {
        const auto socketFd = socket(AF_UNIX, SOCK_STREAM, 0);
        Require(socketFd >= 0, "could not open test socket");
        if (connect(socketFd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
            close(socketFd);
            throw std::runtime_error("raw connect failed");
        }
        return socketFd;
    };

    {
        const auto      fd = open();
        const ScopeExit closeSocket([&]() noexcept { close(fd); });
        auto            channel = Take(listener.Accept(Deadline::After(5s)));
        // One byte beyond the inbound 64 KiB limit.
        const std::array<std::uint8_t, 4> invalid{0, 1, 0, 1};
        Require(write(fd, invalid.data(), invalid.size()) == 4, "raw header write failed");
        const auto rejected = channel.Receive(Deadline::After(5s));
        Require(
            !rejected && rejected.GetError() == std::errc::message_size, "oversize frame accepted");
    }
    {
        const auto                        fd = open();
        const ScopeExit                   closeSocket([&]() noexcept { close(fd); });
        auto                              channel = Take(listener.Accept(Deadline::After(5s)));
        const std::array<std::uint8_t, 5> partial{0, 0, 0, 2, 42};
        Require(write(fd, partial.data(), partial.size()) == 5, "partial frame write failed");
        const auto stalled = channel.Receive(Deadline::After(20ms));
        Require(
            !stalled && stalled.GetError() == std::errc::timed_out,
            "partial frame did not time out");
        const auto closed = channel.Receive(Deadline::After(5s));
        Require(!closed && closed.GetError() == std::errc::not_connected, "partial frame was kept");
    }
}
#endif

/**
 * @brief Dispatches controlled child modes and runs the platform-appropriate IPC suite.
 * @param argc Command-line argument count.
 * @param argv Executable path and optional child arguments.
 * @return Zero on success, one on a failed assertion.
 */
int RunTests(int argc, char** argv) {
    if (argc == 4) {
        return Child(argv[1], {argv[2], argv[3]});
    }

    RunCase("portable error classification", TestErrorClassification);
    const auto name   = "xos-ipc-test." + std::to_string(Process::CurrentId());
    const bool native = IsSupported();
    Require(
        IsCurrentSystemSupported() ==
            (native ? XOS::SystemSupport::SUPPORTED : XOS::SystemSupport::UNSUPPORTED),
        "system support disagrees with the IPC backend");
    if (!native) {
        const Endpoint endpoint{{}, name};
        const auto     listener = Listener::Bind(endpoint);
        const auto     channel  = Channel::Connect(endpoint, Deadline::After(1s));
        Require(
            !listener && listener.GetError() == std::errc::operation_not_supported, "stub bind");
        Require(
            !channel && channel.GetError() == std::errc::operation_not_supported, "stub connect");
        const auto waiting = Channel::ConnectWhenReady(Endpoint::Named(name));
        Require(!waiting && waiting.GetError() == std::errc::operation_not_supported, "stub retry");
        std::cout << "IPC unsupported backend passed\n";
        return 0;
    }

#if defined(_WIN32)
    const std::filesystem::path directory{};
#else
    // Use a short path independent of the build directory and the sockaddr_un limit.
    char pattern[] = "/tmp/xos-i-XXXXXX";
    Require(mkdtemp(pattern) != nullptr, "could not create private IPC test directory");
    const std::filesystem::path directory{pattern};
    const ScopeExit             cleanup([&]() noexcept {
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
    });
#endif
    const auto executable = std::filesystem::absolute(argv[0]);
    RunCase("endpoint validation", [&] { TestInvalidName({directory, name}); });
    RunCase("name-only setup and text exchange", [&] {
        TestNamedEndpoint(executable, name + ".named");
    });
    RunCase("frame limits", [&] { TestFrames({directory, name + ".frames"}); });
    RunCase("waiting for listener", [&] { TestWaitForListener({directory, name + ".wait"}); });
    RunCase("mixed frames under backpressure", [&] {
        TestBackpressure({directory, name + ".backpressure"});
    });
    RunCase("abandoned client recovery", [&] {
        TestAbandonedClient({directory, name + ".abandoned"});
    });
    RunCase(
        "stalled receiver recovery", [&] { TestStalledReceiver({directory, name + ".stalled"}); });
#if !defined(_WIN32)
    RunCase("wire format", [&] { TestWireFormat({directory, name + ".wire"}); });
#endif
    RunCase("process exchange", [&] { TestProcesses(executable, {directory, name + ".process"}); });
    RunCase("listener crash recovery", [&] {
        TestCrashRecovery(executable, {directory, name + ".crash"});
    });
    std::cout << "IPC native backend passed\n";
    return 0;
}

}  // namespace

/**
 * @brief Runs the IPC regression suite and prints a diagnostic on failure.
 * @param argc Command-line argument count.
 * @param argv Executable path and test arguments.
 * @return Zero on success, one on failure.
 */
int main(int argc, char** argv) {
    try {
        return RunTests(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

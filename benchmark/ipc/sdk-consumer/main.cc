/**
 * @file main.cc
 * @brief Verifies the installed SDK without using workspace headers or build targets.
 */

#if defined(_WIN32) && !defined(__CYGWIN__)
// Exercise SDK inclusion after Win32 headers without requiring NOMINMAX.
#include <windows.h>
#endif
#include <ipc/ipc.h>

#include <chrono>
#include <functional>
#include <iostream>
#if !defined(XOS_IPC_SDK_STUB)
#include <future>
#endif

using namespace std::chrono_literals;

#if !defined(XOS_IPC_SDK_STUB)
#if defined(_WIN32) && !defined(__CYGWIN__)
/**
 * @brief Check that cancelling an overlapped accept leaves a usable pipe instance.
 */
bool TestPipeRecovery(const XOS::Ipc::Endpoint& endpoint) {
    using namespace XOS::Ipc;
    using XOS::Common::Deadline;
    auto listener = Listener::Bind(endpoint);
    if (!listener) {
        return false;
    }
    auto idle = listener.GetValue().Accept(Deadline::After(20ms));
    if (idle || idle.GetError() != std::errc::timed_out) {
        return false;
    }
    auto client = Channel::Connect(endpoint, Deadline::After(1s));
    if (!client) {
        return false;
    }
    // The only pipe instance is occupied until Accept publishes its replacement.
    auto busy = Channel::Connect(endpoint, Deadline::After(1s));
    if (busy || !IsRetryableConnectError(busy.GetError())) {
        return false;
    }
    auto peer = listener.GetValue().Accept(Deadline::After(1s));
    if (!peer || !client.GetValue().SendText("ready")) {
        return false;
    }
    auto message = peer.GetValue().ReceiveText(Deadline::After(1s));
    return message && message.GetValue() == "ready" &&
           Channel::Connect(endpoint, Deadline::After(1s));
}
#endif

/**
 * @brief Confirms cancellation after a peer receives a request but withholds its reply.
 * @param endpoint Address in the relocated SDK test's private namespace.
 * @return True if cancellation reports that the request may already have arrived.
 */
bool TestCancelledRequest(const XOS::Ipc::Endpoint& endpoint) {
    using namespace XOS::Ipc;
    auto listener = Listener::Bind(endpoint);
    if (!listener) {
        return false;
    }
    auto                completed = std::make_shared<std::promise<TextReply>>();
    auto                future    = completed->get_future();
    RequestCancellation cancellation;
    const auto          sent = RequestTextAsync(
        endpoint,
        "cancel",
        [completed](TextReply reply) { completed->set_value(std::move(reply)); },
        XOS::Common::Deadline::After(5s),
        cancellation);
    if (!sent) {
        return false;
    }
    auto peer = listener.GetValue().Accept();
    if (!peer || !peer.GetValue().ReceiveText()) {
        cancellation.Cancel();
        return false;
    }
    cancellation.Cancel();
    if (future.wait_for(2s) != std::future_status::ready) {
        return false;
    }
    const auto result = future.get();
    return !result && ClassifyError(result.GetError().code_) == ErrorKind::CANCELLED &&
           result.GetError().delivery_unknown_;
}

/**
 * @brief Exchanges text through a caller-provided private directory.
 * @param directory Existing private runtime directory accessible to both sides.
 * @return True when the native connection delivers the expected contents.
 */
bool TestPrivateEndpoint(const std::filesystem::path& directory) {
    using namespace XOS::Ipc;

    /*
     * Some target standard libraries provide path without a hash specialization for it.
     */
    const auto id       = std::hash<std::filesystem::path::string_type>{}(directory.native());
    const auto name     = "sdk." + std::to_string(id);
    const auto endpoint = Endpoint::Named(name, directory);
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (!TestPipeRecovery(endpoint)) {
        std::cerr << "Named pipe recovery after timeout or busy instance failed.\n";
        return false;
    }
#endif
    auto       server   = TextServer::StartConcurrent(
        endpoint, [](std::string_view text) { return std::string(text); }, {}, 5s);
    if (!server) {
        std::cerr << DescribeError(server.GetError()) << ' ' << server.GetError().message() << '\n';
        return false;
    }
    bool                matched   = false;
    auto                silent    = Channel::ConnectWhenReady(endpoint);
    auto                completed = std::make_shared<std::promise<TextReply>>();
    auto                future    = completed->get_future();
    RequestCancellation cancellation;
    const auto          sent = RequestTextAsync(
        endpoint,
        "你好 IPC",
        [completed](TextReply reply) { completed->set_value(std::move(reply)); },
        XOS::Common::Deadline::After(2s),
        cancellation);
    if (sent && future.wait_for(4s) == std::future_status::ready) {
        const auto reply = future.get();
        matched          = silent && reply && reply.GetValue() == "你好 IPC";
    }
    cancellation.Cancel();
    if (silent) {
        silent.GetValue().Close();
    }
    server.GetValue().Stop();
    if (!server.GetValue().WaitStopped() || !matched) {
        std::cerr << "The packaged text server did not complete its exchange.\n";
        return false;
    }
    if (!TestCancelledRequest(endpoint)) {
        std::cerr << "The packaged SDK did not cancel a pending reply correctly.\n";
        return false;
    }
    return true;
}
#else

/**
 * @brief Exercises all entry points without requiring native threads or a runtime directory.
 * @return True when unsupported operations fail at submission without invoking callbacks.
 */
bool TestUnsupported() {
    using namespace XOS::Ipc;

    /*
     * A valid name must fail just as promptly as an invalid one on a stub target.
     */
    const auto endpoint = Endpoint::Named("sdk.probe");
    bool       called   = false;
    const auto handler  = [&](std::string_view) {
        called = true;
        return std::string{};
    };
    const auto reply       = [&](TextReply) { called = true; };
    const auto error       = [&](std::error_code) { called = true; };
    const auto unsupported = [](const auto& result) {
        return !result && result.GetError() == std::errc::operation_not_supported &&
               ClassifyError(result.GetError()) == ErrorKind::UNSUPPORTED &&
               !IsRetryableConnectError(result.GetError());
    };

    /*
     * Neither request overload may start a pending exchange or retain the callbacks.
     */
    RequestCancellation cancellation;
    const auto          deadline = XOS::Common::Deadline::After(1s);
    return unsupported(Listener::Bind(endpoint)) &&
           unsupported(Channel::Connect(endpoint, deadline)) &&
           unsupported(Channel::ConnectWhenReady(endpoint, deadline)) &&
           unsupported(TextServer::Start(endpoint, handler, error)) &&
           unsupported(TextServer::StartConcurrent(endpoint, handler, error)) &&
           unsupported(RequestTextAsync(endpoint, "probe", reply)) &&
           unsupported(RequestTextAsync(endpoint, "probe", reply, deadline, cancellation)) &&
           !called;
}
#endif

/**
 * @brief Verifies the installed public APIs are linked and report the selected backend.
 * @param argc Argument count, including an optional backend requirement and native directory.
 * @param argv Program name, optional mode and path for a native exchange.
 * @return Zero for valid support and exchange, or valid unsupported semantics without a directory.
 */
int main(int argc, char** argv) {
    using XOS::Common::Deadline;
    using namespace XOS::Ipc;
    const auto invalid  = Endpoint::Named("..");
    const auto listener = Listener::Bind(invalid);
    const auto channel  = Channel::Connect(invalid, Deadline::After(1s));
    const auto waiting  = Channel::ConnectWhenReady(invalid, Deadline::After(1s));
    const auto server   = TextServer::Start(invalid, [](std::string_view) { return ""; });
    const auto concurrent =
        TextServer::StartConcurrent(invalid, [](std::string_view) { return ""; });
    const bool supported = IsSupported();
    const auto expected =
        supported ? std::errc::invalid_argument : std::errc::operation_not_supported;
    const auto category = supported ? ErrorKind::INVALID_ADDRESS : ErrorKind::UNSUPPORTED;
#if defined(XOS_IPC_SDK_STUB)
    const bool backendValid =
        !supported && IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED &&
        (argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--stub")) && TestUnsupported();
#else
    const bool backendValid =
        supported && IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED &&
        (argc == 1 ||
         (argc == 2 && std::string_view(argv[1]) != "--stub" && TestPrivateEndpoint(argv[1])) ||
         (argc == 3 && std::string_view(argv[1]) == "--native" && TestPrivateEndpoint(argv[2])));
#endif
    const bool valid =
        !listener && listener.GetError() == expected && !channel &&
        channel.GetError() == expected && !waiting && waiting.GetError() == expected &&
        ClassifyError(waiting.GetError()) == category &&
        !DescribeError(waiting.GetError()).empty() && !server && server.GetError() == expected &&
        !concurrent && concurrent.GetError() == expected && backendValid;
    std::cout << (valid ? "IPC installed SDK passed\n" : "IPC installed SDK failed\n");
    return valid ? 0 : 1;
}

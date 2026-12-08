/**
 * @file main.cc
 * @brief Verifies the installed SDK without using workspace headers or build targets.
 */

#include <ipc/ipc.h>

#include <chrono>
#include <iostream>
#if !defined(__wasi__) && !defined(__EMSCRIPTEN__)
#include <future>
#endif

using namespace std::chrono_literals;

#if !defined(__wasi__) && !defined(__EMSCRIPTEN__)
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
#endif

/**
 * @brief Exchanges text through a caller-provided private directory.
 * @param directory Existing private runtime directory accessible to both sides.
 * @return True when the native connection delivers the expected contents.
 */
bool TestPrivateEndpoint(const std::filesystem::path& directory) {
    using namespace XOS::Ipc;
    const auto name     = "sdk." + std::to_string(std::hash<std::filesystem::path>{}(directory));
    const auto endpoint = Endpoint::Named(name, directory);
    auto       server   = TextServer::StartConcurrent(
        endpoint, [](std::string_view text) { return std::string(text); }, {}, 5s);
    if (!server) {
        std::cerr << DescribeError(server.GetError()) << ' ' << server.GetError().message() << '\n';
        return false;
    }
    bool matched = false;
#if !defined(__wasi__) && !defined(__EMSCRIPTEN__)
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
#endif
    server.GetValue().Stop();
    if (!server.GetValue().WaitStopped() || !matched) {
        std::cerr << "The packaged text server did not complete its exchange.\n";
        return false;
    }
#if !defined(__wasi__) && !defined(__EMSCRIPTEN__)
    if (!TestCancelledRequest(endpoint)) {
        std::cerr << "The packaged SDK did not cancel a pending reply correctly.\n";
        return false;
    }
#endif
    return true;
}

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
    const auto unavailable =
        supported ? Result<void>::Success() : RequestTextAsync(invalid, "probe", [](TextReply) {});
    const bool asyncValid =
        supported || (!unavailable && unavailable.GetError() == std::errc::operation_not_supported);
    bool backendValid = argc <= 1;
    if (argc == 2) {
        const std::string_view mode(argv[1]);
        backendValid = mode == "--stub" ? !supported : supported && TestPrivateEndpoint(argv[1]);
    } else if (argc == 3 && std::string_view(argv[1]) == "--native") {
        backendValid = supported && TestPrivateEndpoint(argv[2]);
    }
    const bool valid = !listener && listener.GetError() == expected && !channel &&
                       channel.GetError() == expected && !waiting &&
                       waiting.GetError() == expected &&
                       ClassifyError(waiting.GetError()) == category &&
                       !DescribeError(waiting.GetError()).empty() && asyncValid && !server &&
                       server.GetError() == expected && !concurrent &&
                       concurrent.GetError() == expected && backendValid;
    std::cout << (valid ? "IPC installed SDK passed\n" : "IPC installed SDK failed\n");
    return valid ? 0 : 1;
}

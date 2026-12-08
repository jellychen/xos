/**
 * @file activation-demo.cc
 * @brief Demonstrates single-instance activation and dispatch by a console application.
 */

#include <ipc/ipc.h>

#include <common/json/codec.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>

namespace {

using XOS::Common::Deadline;
using XOS::Common::Value;
using namespace XOS::Ipc;
using namespace std::chrono_literals;

/**
 * @brief Application protocol version, status replies and receipt confirmation.
 */
constexpr std::int64_t                kVersion = 1;
constexpr std::array<std::uint8_t, 1> kAccepted{1};
constexpr std::array<std::uint8_t, 1> kReceived{2};
constexpr std::array<std::uint8_t, 1> kRejected{3};

/**
 * @brief Exit codes for an explicit refusal and for a request that may have arrived.
 */
constexpr int kActivationRejected = 4;
constexpr int kDeliveryUnknown    = 5;

/**
 * @brief Prints a portable explanation alongside the original error.
 * @param operation Operation that failed.
 * @param error Original error from IPC.
 */
void ReportError(std::string_view operation, const std::error_code& error) {
    std::cerr << operation << ": " << DescribeError(error) << " (" << error.message() << ")\n";
}

/**
 * @brief Converts a filesystem path to UTF-8 without consulting the current code page.
 * @param path Native file path.
 * @return Owned UTF-8 text.
 */
std::string ToUtf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

/**
 * @brief Encodes an activation or file-open request.
 * @param files Absolute paths to send in their original order.
 * @return JSON text or an encoding error.
 */
auto EncodeRequest(const Value::Array& files) {
    return XOS::Common::WriteJson(Value(Value::Object{
        {
         {"version", Value(kVersion)},
         {"operation", Value(files.empty() ? "activate" : "open_files")},
         {"files", Value(files)},
         }
    }));
}

/**
 * @brief Validates a bounded request and extracts its file list.
 * @param text Complete IPC payload.
 * @return Absolute UTF-8 path list, empty for activation, or no value for an invalid request.
 */
std::optional<Value::Array> DecodeRequest(std::string_view text) {
    const auto request = XOS::Common::ParseJson(text);
    if (!request) {
        return {};
    }

    const auto& value     = request.GetValue();
    const auto* version   = value.FindScalar<std::int64_t>("version");
    const auto* operation = value.FindScalar<std::string>("operation");
    const auto* list      = value.Find("files");
    const auto* files     = list ? list->GetArray() : nullptr;
    if (!version || *version != kVersion || !operation || !files ||
        *operation != (files->empty() ? "activate" : "open_files")) {
        return {};
    }
    for (const auto& entry : *files) {
        const auto* file = entry.GetScalar<std::string>();
        if (!file || file->find('\0') != std::string::npos ||
            !std::filesystem::path(std::u8string(file->begin(), file->end())).is_absolute()) {
            return {};
        }
    }
    return *files;
}

/**
 * @brief Handles an activation on the application's main thread.
 * @param files Accepted paths, empty for plain activation.
 */
void Dispatch(const Value::Array& files) {
    if (files.empty()) {
        std::cout << "activate\n";
    }
    for (const auto& entry : files) {
        std::cout << "open_files " << *entry.GetScalar<std::string>() << '\n';
    }
}

/**
 * @brief Receives one valid activation and confirms its acceptance.
 * @param listener Bound listener.
 * @return Owned file list, or no result if the console host stopped waiting.
 */
std::optional<Value::Array> ServeActivation(Listener& listener) {
    const auto  expires = Deadline::After(20s);
    std::string message;
    while (!expires.IsExpired()) {
        auto accepted = listener.Accept(expires);
        if (!accepted) {
            const auto& error = accepted.GetError();
            if (error == std::errc::connection_reset || error == std::errc::connection_aborted) {
                continue;
            }
            if (error == std::errc::timed_out) {
                break;
            }
            ReportError("accept", error);
            return {};
        }
        auto&      channel = accepted.GetValue();
        const auto deadline =
            Deadline(std::min(expires.GetTimePoint(), Deadline::After(2s).GetTimePoint()));
        if (!channel.ReceiveTextInto(message, deadline)) {
            continue;
        }
        auto files = DecodeRequest(message);

        // Keep the reply available even if the client reads it just before the deadline.
        if (channel.Send(files ? kAccepted : kRejected, deadline)) {
            static_cast<void>(channel.Receive(deadline));
        }
        if (files) {
            return files;
        }
    }
    std::cerr << "no activation request was accepted before the deadline\n";
    return {};
}

/**
 * @brief Waits for one forwarded activation and dispatches it in the console host.
 * @param listener Bound listener that owns the single-instance address.
 * @param name Address name reported once the receiver is ready.
 * @param files Files requested directly when the primary started.
 * @return Zero on completion or one on error.
 */
int RunPrimary(Listener& listener, std::string_view name, const Value::Array& files) {
    if (!files.empty()) {
        Dispatch(files);
    }
    std::cout << "listening " << name << '\n' << std::flush;
    auto received = ServeActivation(listener);
    if (!received) {
        return 1;
    }
    Dispatch(*received);
    return 0;
}

/**
 * @brief Sends one request and waits for the primary's acceptance.
 * @param channel Connected stream.
 * @param request Encoded application request.
 * @param deadline Absolute deadline for the complete exchange.
 * @return Zero on acceptance, one before delivery, four on refusal, or five if delivery is unknown.
 */
int Forward(Channel& channel, std::string_view request, Deadline deadline) {
    const auto sent = channel.SendText(request, deadline);
    if (!sent) {
        ReportError("send", sent.GetError());
        // An open channel survived a check before transmission. A closed one may have sent bytes.
        return channel.IsOpen() ? 1 : kDeliveryUnknown;
    }

    const auto reply = channel.Receive(deadline);
    if (reply && std::ranges::equal(reply.GetValue(), kRejected)) {
        static_cast<void>(channel.Send(kReceived, deadline));
        std::cerr << "the primary rejected the activation request\n";
        return kActivationRejected;
    }
    if (!reply || !std::ranges::equal(reply.GetValue(), kAccepted)) {
        // The host may have dispatched the request before its reply was lost.
        std::cerr << "activation was sent, but acceptance is unknown\n";
        if (!reply) {
            ReportError("receive confirmation", reply.GetError());
        }
        return kDeliveryUnknown;
    }
    static_cast<void>(channel.Send(kReceived, deadline));
    std::cout << "accepted\n";
    return 0;
}

/**
 * @brief Publishes the single-instance endpoint or forwards the request to its current owner.
 * @param endpoint Local address used by both instances.
 * @param files Absolute file paths to pass to the primary.
 * @return Demo exit code.
 */
int Activate(const Endpoint& endpoint, const Value::Array& files) {
    if (!IsSupported()) {
        std::cerr << "unsupported\n";
        return 77;
    }

    const auto encoded = EncodeRequest(files);
    if (!encoded || encoded.GetValue().size() > kMaxMessageSize) {
        std::cerr << "activation request is invalid or too large\n";
        return 1;
    }
    const auto deadline = Deadline::After(5s);
    while (!deadline.IsExpired()) {
        auto listener = Listener::Bind(endpoint);
        if (listener) {
            return RunPrimary(listener.GetValue(), endpoint.name_, files);
        }
        const auto& bindError = listener.GetError();
        if (bindError != std::errc::address_in_use) {
            ReportError("bind", bindError);
            return ClassifyError(bindError) == ErrorKind::UNSUPPORTED ? 77 : 1;
        }

        auto connected = Channel::Connect(endpoint, deadline);
        if (connected) {
            try {
                return Forward(connected.GetValue(), encoded.GetValue(), deadline);
            } catch (const std::exception& error) {
                std::cerr << error.what() << '\n';
                return kDeliveryUnknown;
            }
        }
        const auto& error = connected.GetError();
        if (!IsRetryableConnectError(error)) {
            ReportError("connect", error);
            return ClassifyError(error) == ErrorKind::UNSUPPORTED ? 77 : 1;
        }

        // The primary may still be binding, or may have stopped before publishing.
        std::this_thread::sleep_for(
            std::min(std::chrono::duration_cast<Deadline::Duration>(10ms), deadline.Remaining()));
    }
    std::cerr << "the primary did not become ready before the deadline\n";
    return 1;
}

}  // namespace

/**
 * @brief Runs the demo with native command-line paths.
 * @param argc Argument count.
 * @param argv Private runtime directory, profile name and optional files.
 * @return Zero on success, 77 for unsupported, or another demo failure status.
 */
#if defined(_WIN32)
int wmain(int argc, wchar_t** argv) try {
#else
int main(int argc, char** argv) try {
#endif
    if (argc < 3) {
        std::cerr << "usage: ipc_activation_demo PRIVATE_DIRECTORY ENDPOINT_NAME [FILES...]\n";
        return 1;
    }

    std::error_code error;
    const auto      directory = std::filesystem::absolute(argv[1], error);
    if (error || !std::filesystem::is_directory(directory, error)) {
        std::cerr << "create the private runtime directory before running the demo\n";
        return 1;
    }

    Value::Array files;
    for (int index = 3; index < argc; ++index) {
        const auto path = std::filesystem::absolute(argv[index], error);
        if (error) {
            std::cerr << error.message() << '\n';
            return 1;
        }
        files.emplace_back(ToUtf8(path));
    }
    return Activate({directory, ToUtf8(argv[2])}, files);
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

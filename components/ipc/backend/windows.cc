/**
 * @file windows.cc
 * @brief Transports local IPC over overlapped Windows named pipes.
 */

#include "native-listener.h"

#include "endpoint-name.h"
#include "windows-handle.h"

#include <array>
#include <chrono>
#include <cstring>
#include <utility>

namespace XOS::Ipc {

/**
 * @brief Reports that the desktop named pipe backend was built.
 * @return True.
 */
bool IsSupported() noexcept {
    return true;
}

namespace Detail {
namespace {

/**
 * @brief Normalizes common transport errors and preserves other native diagnostics.
 * @param code Win32 error from the failed call.
 * @return Portable or native error code.
 */
std::error_code PipeError(DWORD code = GetLastError()) noexcept {
    switch (code) {
    case ERROR_ACCESS_DENIED:      return std::make_error_code(std::errc::permission_denied);
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:     return std::make_error_code(std::errc::no_such_file_or_directory);
    case ERROR_BROKEN_PIPE:
    case ERROR_PIPE_NOT_CONNECTED:
    case ERROR_NO_DATA:            return std::make_error_code(std::errc::connection_reset);
    case ERROR_PIPE_BUSY:          return std::make_error_code(std::errc::resource_unavailable_try_again);
    case ERROR_NOT_SUPPORTED:
    case ERROR_CALL_NOT_IMPLEMENTED:
        return std::make_error_code(std::errc::operation_not_supported);
    default: return {static_cast<int>(code), std::system_category()};
    }
}

/**
 * @brief Opens a process's primary token to query the logon identity.
 * @param process Borrowed process handle.
 * @return Owned query token or an error.
 */
Result<Handle> OpenToken(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) {
        return Result<Handle>::Failure(PipeError());
    }
    return Result<Handle>::Success(Handle(token));
}

/**
 * @brief Queries the unique identifier of the token's logon session.
 * @param token Borrowed token with TOKEN_QUERY access.
 * @return Logon identifier or an error.
 */
Result<LUID> LogonId(HANDLE token) {
    TOKEN_STATISTICS statistics{};
    DWORD            length = 0;
    if (!GetTokenInformation(token, TokenStatistics, &statistics, sizeof(statistics), &length)) {
        return Result<LUID>::Failure(PipeError());
    }
    return Result<LUID>::Success(statistics.AuthenticationId);
}

/**
 * @brief Derives the per-logon key for the pipe and publication guard from a validated name and a
 * logon identity.
 * @param endpoint Portable application-qualified endpoint.
 * @param identity Current process logon identity.
 * @return Native object name without a namespace prefix.
 */
std::wstring EndpointKey(const Endpoint& endpoint, const LUID& identity) {
    std::wstring name = L"xos-ipc.";
    name += std::to_wstring(identity.HighPart) + L"." + std::to_wstring(identity.LowPart) + L".";
    name.append(endpoint.name_.begin(), endpoint.name_.end());
    return name;
}

/**
 * @brief Retrieves the logon SID used to restrict the pipe's DACL.
 * @param token Borrowed query token.
 * @return Owned SID bytes or a system or access error.
 */
Result<std::vector<std::uint8_t>> ReadLogonSid(HANDLE token) {
    using SidResult = Result<std::vector<std::uint8_t>>;
    DWORD size      = 0;
    if (GetTokenInformation(token, TokenLogonSid, nullptr, 0, &size) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        return SidResult::Failure(std::make_error_code(std::errc::permission_denied));
    }
    std::vector<std::uint8_t> storage(size);
    if (!GetTokenInformation(token, TokenLogonSid, storage.data(), size, &size)) {
        return SidResult::Failure(PipeError());
    }
    const auto* groups = reinterpret_cast<const TOKEN_GROUPS*>(storage.data());
    if (groups->GroupCount != 1 || !IsValidSid(groups->Groups[0].Sid)) {
        return SidResult::Failure(std::make_error_code(std::errc::permission_denied));
    }
    const auto* sid = static_cast<const std::uint8_t*>(groups->Groups[0].Sid);
    return SidResult::Success(
        std::vector<std::uint8_t>(sid, sid + GetLengthSid(groups->Groups[0].Sid)));
}

/**
 * @brief Creates a named object with a DACL restricted to the current logon SID.
 * @param sid Borrowed logon SID.
 * @param access Object-specific access mask.
 * @param create Creates an object using the temporary security attributes.
 * @return Owned object or an error.
 */
template <class Create>
Result<Handle> CreateRestricted(std::span<std::uint8_t> sid, DWORD access, const Create& create) {
    const auto aclSize =
        static_cast<DWORD>(sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) + sid.size());
    std::vector<std::uint8_t> storage(aclSize);
    auto*                     acl = reinterpret_cast<ACL*>(storage.data());
    SECURITY_DESCRIPTOR       descriptor{};
    if (!InitializeAcl(acl, aclSize, ACL_REVISION) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, access, sid.data()) ||
        !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE)) {
        return Result<Handle>::Failure(PipeError());
    }
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
    return create(attributes);
}

/**
 * @brief Reserves an endpoint until the listener releases its publication guard.
 * @param key Application name scoped to the current logon.
 * @param sid Borrowed logon SID.
 * @return First owner of the event or address_in_use for an existing publisher.
 */
Result<Handle> ReserveEndpoint(const std::wstring& key, std::span<std::uint8_t> sid) {
    const auto name = L"Local\\" + key;
    return CreateRestricted(sid, EVENT_ALL_ACCESS, [&](SECURITY_ATTRIBUTES& attributes) {
        // A named event's existence spans accepted connections and needs no thread ownership.
        SetLastError(ERROR_SUCCESS);
        Handle     marker(CreateEventW(&attributes, FALSE, FALSE, name.c_str()));
        const auto code = GetLastError();
        if (!marker.Get()) {
            return Result<Handle>::Failure(PipeError(code));
        }
        if (code == ERROR_ALREADY_EXISTS) {
            return Result<Handle>::Failure(std::make_error_code(std::errc::address_in_use));
        }
        return Result<Handle>::Success(std::move(marker));
    });
}

/**
 * @brief Creates one server instance using a DACL restricted to the current logon SID.
 * @param name Native pipe name.
 * @param sid Borrowed logon SID.
 * @param first Requests exclusive publication of the pipe name.
 * @return Owned pipe or an error.
 */
Result<Handle> CreatePipe(const std::wstring& name, std::span<std::uint8_t> sid, bool first) {
    return CreateRestricted(
        sid, FILE_GENERIC_READ | FILE_GENERIC_WRITE, [&](SECURITY_ATTRIBUTES& attributes) {
            DWORD mode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
            if (first) {
                mode |= FILE_FLAG_FIRST_PIPE_INSTANCE;
            }
            constexpr DWORD kBufferSize =
                static_cast<DWORD>(kMaxMessageSize + sizeof(std::uint32_t));
            Handle pipe(CreateNamedPipeW(
                name.c_str(),
                mode,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_REJECT_REMOTE_CLIENTS,
                PIPE_UNLIMITED_INSTANCES,
                kBufferSize,
                kBufferSize,
                0,
                &attributes));
            if (!pipe.Get()) {
                // Win32 returns access denied when an exclusive first instance already exists.
                const auto code  = GetLastError();
                const auto error = first && code == ERROR_ACCESS_DENIED
                                       ? std::make_error_code(std::errc::address_in_use)
                                       : PipeError(code);
                return Result<Handle>::Failure(error);
            }
            return Result<Handle>::Success(std::move(pipe));
        });
}

/**
 * @brief Verifies that the pipe belongs to a server in the expected logon session.
 * @param pipe Connected client handle.
 * @param identity Current process logon identity.
 * @return Empty error for an authorized server, or an access or transport error.
 */
std::error_code CheckServer(HANDLE pipe, const LUID& identity) {
    ULONG pid = 0;
    if (!GetNamedPipeServerProcessId(pipe, &pid)) {
        return PipeError();
    }
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process.Get()) {
        return PipeError();
    }
    const auto token = OpenToken(process.Get());
    if (!token) {
        return token.GetError();
    }
    const auto server = LogonId(token.GetValue().Get());
    if (!server) {
        return server.GetError();
    }
    const auto& actual = server.GetValue();
    return actual.HighPart == identity.HighPart && actual.LowPart == identity.LowPart
               ? std::error_code{}
               : std::make_error_code(std::errc::permission_denied);
}

/**
 * @brief Waits for one overlapped operation and drains cancellation before its buffers expire.
 * @param pipe Borrowed pipe with a pending operation.
 * @param request Request whose event and buffer must survive until completion.
 * @param deadline Absolute time limit.
 * @return Transferred byte count or an error.
 */
Result<DWORD> Finish(HANDLE pipe, OVERLAPPED& request, Common::Deadline deadline) {
    DWORD count = 0;
    for (;;) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline.Remaining());
        const auto countMs   = remaining.count();
        if (countMs == 0) {
            break;
        }
        const auto timeout = countMs >= INFINITE ? INFINITE - 1 : static_cast<DWORD>(countMs);
        const auto status  = WaitForSingleObject(request.hEvent, timeout);
        if (status == WAIT_OBJECT_0) {
            return GetOverlappedResult(pipe, &request, &count, FALSE)
                       ? Result<DWORD>::Success(count)
                       : Result<DWORD>::Failure(PipeError());
        }
        if (status != WAIT_TIMEOUT) {
            const auto error = PipeError();
            CancelIoEx(pipe, &request);
            GetOverlappedResult(pipe, &request, &count, TRUE);
            return Result<DWORD>::Failure(error);
        }
    }

    // Completion can win the race against cancellation. Preserve its result if it did.
    CancelIoEx(pipe, &request);
    if (GetOverlappedResult(pipe, &request, &count, TRUE)) {
        return Result<DWORD>::Success(count);
    }
    const auto code = GetLastError();
    return Result<DWORD>::Failure(
        code == ERROR_OPERATION_ABORTED ? std::make_error_code(std::errc::timed_out)
                                        : PipeError(code));
}

/**
 * @brief Submits one overlapped byte transfer on the serially owned connection.
 * @param pipe Borrowed connected pipe.
 * @param event Reusable manual-reset event owned by the connection.
 * @param deadline Absolute time limit.
 * @param start Starts ReadFile or WriteFile with the live request.
 * @return Byte count or an error.
 */
template <class Start>
Result<std::size_t>
Transfer(HANDLE pipe, HANDLE event, Common::Deadline deadline, const Start& start) {
    using CountResult = Result<std::size_t>;
    if (deadline.IsExpired()) {
        return CountResult::Failure(std::make_error_code(std::errc::timed_out));
    }
    // ReadFile and WriteFile reset the event themselves before starting overlapped I/O.
    OVERLAPPED request{};
    request.hEvent = event;
    if (start(request)) {
        DWORD count = 0;
        return GetOverlappedResult(pipe, &request, &count, FALSE)
                   ? CountResult::Success(static_cast<std::size_t>(count))
                   : CountResult::Failure(PipeError());
    }
    const auto code = GetLastError();
    if (code != ERROR_IO_PENDING) {
        return CountResult::Failure(PipeError(code));
    }
    const auto result = Finish(pipe, request, deadline);
    return result ? CountResult::Success(static_cast<std::size_t>(result.GetValue()))
                  : CountResult::Failure(result.GetError());
}

/**
 * @brief Owns a connected overlapped pipe and an event for its serialized transfers.
 */
class PipeChannel final : public NativeChannel {
public:

    /**
     * @brief Adopts the connected transport.
     * @param pipe Connected native handle.
     * @param event Manual-reset event for ReadFile and WriteFile.
     */
    PipeChannel(Handle pipe, Handle event) noexcept
        : pipe_(std::move(pipe)), event_(std::move(event)) {
    }

    /**
     * @brief Starts and completes an overlapped read.
     * @param target Borrowed destination buffer.
     * @param deadline Absolute time limit.
     * @return Byte count or an error.
     */
    Result<std::size_t> Read(std::span<std::uint8_t> target, Common::Deadline deadline) override {
        return Transfer(pipe_.Get(), event_.Get(), deadline, [&](OVERLAPPED& request) {
            return ReadFile(
                pipe_.Get(), target.data(), static_cast<DWORD>(target.size()), nullptr, &request);
        });
    }

    /**
     * @brief Coalesces small frames into a single overlapped write.
     * @param prefix Remaining frame header.
     * @param body Remaining payload.
     * @param deadline Absolute time limit.
     * @return Byte count or an error.
     */
    Result<std::size_t> Write(
        std::span<const std::uint8_t> prefix,
        std::span<const std::uint8_t> body,
        Common::Deadline              deadline) override {
        // For large frames, send the short header separately to avoid copying the payload.
        std::array<std::uint8_t, kSmallFrameSize> frame;
        auto                                      source = prefix.empty() ? body : prefix;
        if (!prefix.empty() && !body.empty() && prefix.size() + body.size() <= frame.size()) {
            std::memcpy(frame.data(), prefix.data(), prefix.size());
            std::memcpy(frame.data() + prefix.size(), body.data(), body.size());
            source = std::span(frame.data(), prefix.size() + body.size());
        }
        return Transfer(pipe_.Get(), event_.Get(), deadline, [&](OVERLAPPED& request) {
            return WriteFile(
                pipe_.Get(), source.data(), static_cast<DWORD>(source.size()), nullptr, &request);
        });
    }

private:

    /**
     * @brief Connected pipe handle and serialized I/O completion event.
     */
    Handle pipe_;
    Handle event_;
};

/**
 * @brief Owns a spare instance for accepting the next client.
 */
struct PipeListener final : NativeListener {
    /**
     * @brief Takes the published pipe and retains the data needed to create subsequent instances.
     * @param name Native pipe name.
     * @param sid Owned logon SID.
     * @param guard Publication reservation held throughout the listener lifetime.
     * @param pending First listening instance.
     */
    PipeListener(std::wstring name, std::vector<std::uint8_t> sid, Handle guard, Handle pending)
        : name_(std::move(name)),
          sid_(std::move(sid)),
          guard_(std::move(guard)),
          pending_(std::move(pending)) {
    }

    /**
     * @brief Accepts the current client and publishes a replacement instance before returning.
     * @param deadline Absolute time limit for accepting.
     * @return Owned pipe connection or an error.
     */
    Result<std::unique_ptr<NativeChannel>> Accept(Common::Deadline deadline) override {
        using StreamResult = Result<std::unique_ptr<NativeChannel>>;
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event.Get()) {
            return StreamResult::Failure(PipeError());
        }
        while (!deadline.IsExpired()) {
            if (!ResetEvent(event.Get())) {
                return StreamResult::Failure(PipeError());
            }
            OVERLAPPED request{};
            request.hEvent = event.Get();
            std::error_code connectError;
            if (!ConnectNamedPipe(pending_.Get(), &request)) {
                const auto code = GetLastError();
                if (code == ERROR_IO_PENDING) {
                    const auto result = Finish(pending_.Get(), request, deadline);
                    if (!result) {
                        connectError = result.GetError();
                    }
                } else if (code != ERROR_PIPE_CONNECTED) {
                    connectError = PipeError(code);
                }
            }
            if (connectError == std::errc::connection_reset) {
                // A peer can exit either before or during the overlapped accept.
                if (!DisconnectNamedPipe(pending_.Get()) &&
                    GetLastError() != ERROR_PIPE_NOT_CONNECTED) {
                    return StreamResult::Failure(PipeError());
                }
                continue;
            }
            if (connectError) {
                return StreamResult::Failure(connectError);
            }

            // Keep the published name owned while making room for a subsequent client.
            auto replacement = CreatePipe(name_, sid_, false);
            if (!replacement) {
                // Keep ownership of the name and allow a subsequent accept to recover.
                DisconnectNamedPipe(pending_.Get());
                return StreamResult::Failure(replacement.GetError());
            }
            auto connected = std::move(pending_);
            pending_       = std::move(replacement).GetValue();
            return StreamResult::Success(
                std::make_unique<PipeChannel>(std::move(connected), std::move(event)));
        }
        return StreamResult::Failure(std::make_error_code(std::errc::timed_out));
    }

    /**
     * @brief Published name, DACL identity, publication guard and unaccepted instance.
     */
    std::wstring              name_;
    std::vector<std::uint8_t> sid_;
    Handle                    guard_;
    Handle                    pending_;
};

}  // namespace

/**
 * @brief Sleeps until the next connection attempt.
 * @param retryAt Absolute monotonic time within the connection backoff limit.
 */
void WaitBeforeConnectRetry(Common::Deadline retryAt) {
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(retryAt.Remaining());
    if (remaining.count() > 0) {
        Sleep(static_cast<DWORD>(remaining.count()));
    }
}

/**
 * @brief Opens a named pipe and checks the server identity before handing it to the caller.
 * @param endpoint Name in the current logon session.
 * @param deadline Absolute time limit for starting the connection attempt.
 * @return Connected stream or an error. A busy pipe may be retried by the caller.
 */
Result<std::unique_ptr<NativeChannel>> ConnectNative(
    const Endpoint&  endpoint,
    Common::Deadline deadline) {
    using StreamResult = Result<std::unique_ptr<NativeChannel>>;
    if (!IsEndpointName(endpoint.name_)) {
        return StreamResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (deadline.IsExpired()) {
        return StreamResult::Failure(std::make_error_code(std::errc::timed_out));
    }

    const auto token = OpenToken(GetCurrentProcess());
    if (!token) {
        return StreamResult::Failure(token.GetError());
    }
    const auto identity = LogonId(token.GetValue().Get());
    if (!identity) {
        return StreamResult::Failure(identity.GetError());
    }
    const auto      name = L"\\\\.\\pipe\\" + EndpointKey(endpoint, identity.GetValue());
    constexpr DWORD kClientAccess =
        FILE_READ_DATA | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE;
    constexpr DWORD kClientFlags =
        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION;
    Handle pipe(
        CreateFileW(name.c_str(), kClientAccess, 0, nullptr, OPEN_EXISTING, kClientFlags, nullptr));
    if (!pipe.Get()) {
        return StreamResult::Failure(PipeError());
    }
    if (const auto error = CheckServer(pipe.Get(), identity.GetValue())) {
        return StreamResult::Failure(error);
    }
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.Get()) {
        return StreamResult::Failure(PipeError());
    }
    return StreamResult::Success(std::make_unique<PipeChannel>(std::move(pipe), std::move(event)));
}

/**
 * @brief Publishes the first pipe instance in the caller's logon namespace.
 * @param endpoint Portable application-qualified pipe name.
 * @return Bound listener or a name, access or platform error.
 */
Result<std::unique_ptr<NativeListener>> BindNative(const Endpoint& endpoint) {
    using ListenerResult = Result<std::unique_ptr<NativeListener>>;
    if (!IsEndpointName(endpoint.name_)) {
        return ListenerResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto token = OpenToken(GetCurrentProcess());
    if (!token) {
        return ListenerResult::Failure(token.GetError());
    }
    const auto identity = LogonId(token.GetValue().Get());
    if (!identity) {
        return ListenerResult::Failure(identity.GetError());
    }
    const auto key = EndpointKey(endpoint, identity.GetValue());
    auto       sid = ReadLogonSid(token.GetValue().Get());
    if (!sid) {
        return ListenerResult::Failure(sid.GetError());
    }
    auto guard = ReserveEndpoint(key, sid.GetValue());
    if (!guard) {
        return ListenerResult::Failure(guard.GetError());
    }
    auto name    = L"\\\\.\\pipe\\" + key;
    auto pending = CreatePipe(name, sid.GetValue(), true);
    if (!pending) {
        return ListenerResult::Failure(pending.GetError());
    }
    return ListenerResult::Success(std::make_unique<PipeListener>(
        std::move(name),
        std::move(sid).GetValue(),
        std::move(guard).GetValue(),
        std::move(pending).GetValue()));
}

}  // namespace Detail
}  // namespace XOS::Ipc

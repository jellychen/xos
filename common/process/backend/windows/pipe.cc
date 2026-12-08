/**
 * @file pipe.cc
 * @brief Creates blocking child streams with nonblocking parent endpoints on Windows.
 */

#include "../../process-pipe.h"
#include "../../../functional/scope-exit.h"
#include "../../../uuid/uuid.h"

#include <algorithm>
#include <limits>
#include <thread>

#include <windows.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Wrap the last Win32 stream error.
 * @return Current error in the Windows system category.
 */
std::error_code StreamError() noexcept {
    return {static_cast<int>(GetLastError()), std::system_category()};
}

/**
 * @brief Bound a transfer to the count that Win32 accepts.
 * @param count Requested byte count.
 * @return Count representable by the system API.
 */
DWORD TransferSize(std::size_t count) noexcept {
    return static_cast<DWORD>(
        std::min(count, static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
}

}  // namespace

/**
 * @brief Create one private byte pipe with independent wait modes.
 * @param parentReads True if the parent's end reads child output.
 * @return Parent and child handles with inheritance disabled, or a native error.
 */
ProcessPipePair OpenProcessPipe(bool parentReads) {
    const auto id = Uuid4();
    if (!id) {
        return ProcessPipePair::Failure(id.GetError());
    }
    std::wstring name(L"\\\\.\\pipe\\xos-common-");
    const auto   key = id.GetValue().AsLowercaseString();
    name.append(key.begin(), key.end());
    const auto parent = CreateNamedPipeW(
        name.c_str(),
        (parentReads ? PIPE_ACCESS_INBOUND : PIPE_ACCESS_OUTBOUND) | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        65536,
        65536,
        0,
        nullptr);
    if (parent == INVALID_HANDLE_VALUE) {
        return ProcessPipePair::Failure(StreamError());
    }
    ScopeExit  closeParent([parent]() noexcept { CloseHandle(parent); });
    const auto child = CreateFileW(
        name.c_str(),
        parentReads ? GENERIC_WRITE : GENERIC_READ,
        0,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (child == INVALID_HANDLE_VALUE) {
        return ProcessPipePair::Failure(StreamError());
    }
    ScopeExit closeChild([child]() noexcept { CloseHandle(child); });
    if (!ConnectNamedPipe(parent, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) {
        return ProcessPipePair::Failure(StreamError());
    }
    closeChild.Release();
    closeParent.Release();
    return ProcessPipePair::Success(
        {reinterpret_cast<ProcessHandle>(parent), reinterpret_cast<ProcessHandle>(child)});
}

/**
 * @brief Open the Windows null device without inheriting the parent handle.
 * @param forReading True when the child uses this as stdin.
 * @return Owned handle or a native failure.
 */
Result<ProcessHandle, std::error_code> OpenProcessNull(bool forReading) {
    using OpenResult  = Result<ProcessHandle, std::error_code>;
    const auto handle = CreateFileW(
        L"NUL",
        forReading ? GENERIC_READ : GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    return handle == INVALID_HANDLE_VALUE
               ? OpenResult::Failure(StreamError())
               : OpenResult::Success(reinterpret_cast<ProcessHandle>(handle));
}

/**
 * @brief Duplicate a caller-owned native stream without default inheritance.
 * @param handle Borrowed real Windows handle.
 * @return Owned handle or a native failure.
 */
Result<ProcessHandle, std::error_code> DuplicateProcessStream(ProcessHandle handle) {
    using Duplicated = Result<ProcessHandle, std::error_code>;
    if (handle == 0 || handle == kInheritProcessStream || handle == kMergeProcessStream) {
        return Duplicated::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    HANDLE     copy = nullptr;
    const auto self = GetCurrentProcess();
    return DuplicateHandle(
               self, reinterpret_cast<HANDLE>(handle), self, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS)
               ? Duplicated::Success(reinterpret_cast<ProcessHandle>(copy))
               : Duplicated::Failure(StreamError());
}

/**
 * @brief Release one parent-owned native handle.
 * @param handle Handle or the closed sentinel.
 */
void CloseProcessStream(ProcessHandle handle) noexcept {
    if (handle != kInheritProcessStream) {
        CloseHandle(reinterpret_cast<HANDLE>(handle));
    }
}

/**
 * @brief Read available bytes from the nonblocking parent endpoint.
 * @param handle Parent read handle.
 * @param output Destination buffer.
 * @return Read count, zero at end of stream, or a native or would-block error.
 */
ProcessTransfer ReadProcessStream(ProcessHandle handle, std::span<char> output) noexcept {
    DWORD count = 0;
    if (ReadFile(
            reinterpret_cast<HANDLE>(handle),
            output.data(),
            TransferSize(output.size()),
            &count,
            nullptr)) {
        return ProcessTransfer::Success(count);
    }
    const auto error = GetLastError();
    if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED) {
        return ProcessTransfer::Success(0);
    }
    if (error == ERROR_NO_DATA) {
        return ProcessTransfer::Failure(
            std::make_error_code(std::errc::resource_unavailable_try_again));
    }
    return ProcessTransfer::Failure({static_cast<int>(error), std::system_category()});
}

/**
 * @brief Write while the nonblocking pipe can accept bytes.
 * @param handle Parent write handle.
 * @param input Input bytes.
 * @return Written count or a typed I/O error.
 */
ProcessTransfer WriteProcessStream(ProcessHandle handle, std::string_view input) noexcept {
    DWORD count = 0;
    if (WriteFile(
            reinterpret_cast<HANDLE>(handle),
            input.data(),
            TransferSize(input.size()),
            &count,
            nullptr)) {
        if (count != 0 || input.empty()) {
            return ProcessTransfer::Success(count);
        }
        return ProcessTransfer::Failure(
            std::make_error_code(std::errc::resource_unavailable_try_again));
    }
    const auto error = GetLastError();
    if (error == ERROR_NO_DATA || error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED) {
        return ProcessTransfer::Failure(std::make_error_code(std::errc::broken_pipe));
    }
    return ProcessTransfer::Failure({static_cast<int>(error), std::system_category()});
}

/**
 * @brief Pause briefly before retrying the nonblocking named pipe endpoints.
 * @param endpoints Native endpoints kept open by the communication loop.
 * @param deadline Optional limit on the pause.
 * @return Empty status after the pause.
 */
std::error_code WaitForProcessStreams(
    [[maybe_unused]] const std::array<ProcessHandle, 3>& endpoints,
    std::optional<Deadline>                              deadline) noexcept {
    using namespace std::chrono_literals;
    const auto interval = std::chrono::duration_cast<Deadline::Duration>(1ms);
    std::this_thread::sleep_for(deadline ? std::min(interval, deadline->Remaining()) : interval);
    return {};
}

}  // namespace XOS::Common::Detail

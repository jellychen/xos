/**
 * @file process-win.cc
 * @brief Manages Windows children using non-inheritable process handles.
 */

#include "process.h"
#include "process-state.h"

#ifdef _WIN32

#include <chrono>
#include <string>

#include <windows.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Maximum UTF-16 command line length including CreateProcessW's trailing NUL.
 */
constexpr std::size_t kCommandLineLimit = 32767;

/**
 * @brief Format one argument using the Microsoft C runtime's command line rules.
 * @param command Destination command line.
 * @param argument Borrowed UTF-16 argument, possibly empty.
 */
void AppendQuoted(std::wstring& command, std::wstring_view argument) {
    command.push_back(L'"');
    std::size_t slashes = 0;
    for (const wchar_t unit : argument) {
        if (unit == L'\\') {
            ++slashes;
            continue;
        }
        // Escaping a quote also doubles the backslashes immediately before it.
        command.append(unit == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        command.push_back(unit);
        slashes = 0;
    }
    // Preserve terminal backslashes before the closing quotation mark.
    command.append(slashes * 2, L'\\');
    command.push_back(L'"');
}

/**
 * @brief Capture a Win32 error immediately after an unsuccessful native call.
 * @return Error in the Windows system category.
 */
std::error_code LastProcessError() noexcept {
    return {static_cast<int>(GetLastError()), std::system_category()};
}

/**
 * @brief Encode a steady deadline as a Win32 millisecond timeout.
 * @param deadline Absolute time limit.
 * @return Rounded-up timeout that excludes the reserved INFINITE value.
 */
DWORD NativeTimeout(Deadline deadline) noexcept {
    using Milliseconds            = std::chrono::milliseconds;
    constexpr auto kMaximumFinite = Milliseconds(INFINITE - 1);
    const auto     remaining      = deadline.Remaining();
    const auto     milliseconds =
        remaining >= kMaximumFinite ? kMaximumFinite : std::chrono::ceil<Milliseconds>(remaining);
    return static_cast<DWORD>(milliseconds.count());
}

}  // namespace

/**
 * @brief Indicate that a native launcher is available on desktop Windows.
 * @return Empty error.
 */
std::error_code CheckProcessLaunch() noexcept {
    return {};
}

/**
 * @brief Start an explicit executable without inheriting the parent's process handles.
 * @param state Preallocated destination for the process handle and ID.
 * @param executable Resolved native absolute path.
 * @param arguments UTF-8 arguments validated by the common launcher.
 * @return Success, command length error or a native startup error.
 * @throws std::bad_alloc If command line storage cannot be allocated.
 */
std::error_code LaunchNative(
    ProcessState&                     state,
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments) {
    const auto& program = executable.native();
    if (program.size() >= kCommandLineLimit - 2) {
        return std::make_error_code(std::errc::argument_list_too_long);
    }

    std::wstring command;
    std::wstring converted;
    AppendQuoted(command, program);
    if (command.size() >= kCommandLineLimit) {
        return std::make_error_code(std::errc::argument_list_too_long);
    }
    for (const auto argument : arguments) {
        // UTF-8 cannot use more than three encoded bytes per UTF-16 unit.
        if (argument.size() >= kCommandLineLimit * 3) {
            return std::make_error_code(std::errc::argument_list_too_long);
        }
        converted.clear();
        if (!argument.empty()) {
            const auto length = static_cast<int>(argument.size());
            const auto needed = MultiByteToWideChar(
                CP_UTF8, MB_ERR_INVALID_CHARS, argument.data(), length, nullptr, 0);
            if (needed == 0) {
                return LastProcessError();
            }
            if (static_cast<std::size_t>(needed) >= kCommandLineLimit - command.size()) {
                return std::make_error_code(std::errc::argument_list_too_long);
            }
            converted.resize(static_cast<std::size_t>(needed));
            if (MultiByteToWideChar(
                    CP_UTF8,
                    MB_ERR_INVALID_CHARS,
                    argument.data(),
                    length,
                    converted.data(),
                    needed) == 0) {
                return LastProcessError();
            }
        }
        command.push_back(L' ');
        AppendQuoted(command, converted);
        if (command.size() >= kCommandLineLimit) {
            return std::make_error_code(std::errc::argument_list_too_long);
        }
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION created{};
    if (!CreateProcessW(
            program.c_str(),
            command.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            nullptr,
            &startup,
            &created)) {
        return LastProcessError();
    }

    CloseHandle(created.hThread);
    state.id_     = created.dwProcessId;
    state.handle_ = reinterpret_cast<std::uintptr_t>(created.hProcess);
    return {};
}

/**
 * @brief Wait on the process handle before reading its full native exit code.
 * @param state Owned process handle and child ID.
 * @param deadline Absolute time limit, or none for an indefinite wait.
 * @return Cached-ready exit code, timed_out or a native error.
 */
ProcessExitResult WaitNative(ProcessState& state, std::optional<Deadline> deadline) noexcept {
    const auto process = reinterpret_cast<HANDLE>(state.handle_);
    for (;;) {
        const auto result =
            WaitForSingleObject(process, deadline ? NativeTimeout(*deadline) : INFINITE);
        if (result == WAIT_OBJECT_0) {
            DWORD exitCode = 0;
            if (!GetExitCodeProcess(process, &exitCode)) {
                return ProcessExitResult::Failure(LastProcessError());
            }
            // A process can legitimately exit with the numeric value of STILL_ACTIVE.
            return ProcessExitResult::Success(
                Process::ExitStatus{Process::ExitKind::EXITED, exitCode});
        }
        if (result == WAIT_FAILED) {
            return ProcessExitResult::Failure(LastProcessError());
        }
        if (result != WAIT_TIMEOUT || !deadline) {
            return ProcessExitResult::Failure(std::make_error_code(std::errc::io_error));
        }
        if (deadline->IsExpired()) {
            return ProcessExitResult::Failure(std::make_error_code(std::errc::timed_out));
        }
    }
}

/**
 * @brief Request immediate termination with a nonzero Windows exit code.
 * @param state Owned process handle.
 * @return Success on acceptance or a native error.
 */
std::error_code TerminateNative(const ProcessState& state) noexcept {
    constexpr UINT kTerminatedExitCode = 1;
    return TerminateProcess(reinterpret_cast<HANDLE>(state.handle_), kTerminatedExitCode)
               ? std::error_code{}
               : LastProcessError();
}

/**
 * @brief Release the Windows reference while leaving the process independently scheduled.
 * @param state Owned child state.
 */
void DetachNative(std::unique_ptr<ProcessState> state) noexcept {
    CloseHandle(reinterpret_cast<HANDLE>(state->handle_));
}

/**
 * @brief Obtain the process identifier from Win32.
 * @return Current process identifier.
 */
Process::Id CurrentNativeProcessId() noexcept {
    return GetCurrentProcessId();
}

}  // namespace XOS::Common::Detail

#endif  // _WIN32

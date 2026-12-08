/**
 * @file process.cc
 * @brief Manages Windows children using non-inheritable process handles.
 */

#include "../../process-state.h"
#include "../../launch-settings.h"
#include "../../process-pipe.h"
#include "../../../functional/scope-exit.h"
#include "../../../path/detail.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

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

/**
 * @brief Encode and sort a replacement environment in Win32's UTF-16 block format.
 * @param variables Validated environment names and values.
 * @return Writable Unicode block with its double terminator, or a duplicate-name error.
 */
Result<std::wstring, std::error_code> EnvironmentBlock(const Subprocess::Environment& variables) {
    using Block = Result<std::wstring, std::error_code>;
    std::vector<std::wstring> entries;
    entries.reserve(variables.size());
    for (const auto& [key, value] : variables) {
        entries.push_back(Path::Detail::MakeNative(key + "=" + value).native());
    }
    const auto compareNames = [](std::wstring_view left, std::wstring_view right) {
        const auto leftLength  = static_cast<int>(left.find(L'='));
        const auto rightLength = static_cast<int>(right.find(L'='));
        return CompareStringOrdinal(left.data(), leftLength, right.data(), rightLength, TRUE);
    };
    std::sort(entries.begin(), entries.end(), [&](const auto& left, const auto& right) {
        return compareNames(left, right) == CSTR_LESS_THAN;
    });
    if (std::adjacent_find(
            entries.begin(), entries.end(), [&](const auto& left, const auto& right) {
                return compareNames(left, right) == CSTR_EQUAL;
            }) != entries.end()) {
        return Block::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    std::wstring block;
    for (const auto& entry : entries) {
        block.append(entry);
        block.push_back(L'\0');
    }
    if (block.empty()) {
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return Block::Success(std::move(block));
}

/**
 * @brief Create a child with only the intended standard handles eligible for inheritance.
 * @param program Absolute native executable spelling.
 * @param command Writable, quoted UTF-16 command line.
 * @param settings Optional subprocess configuration.
 * @param created Receives handles for the new process and its initial thread.
 * @return Empty status or the first native setup or launch error.
 */
std::error_code CreateChild(
    const std::wstring&          program,
    std::wstring&                command,
    const ProcessLaunchSettings* settings,
    PROCESS_INFORMATION&         created) {
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(STARTUPINFOW);
    std::wstring               environment;
    DWORD                      flags     = 0;
    const wchar_t*             directory = nullptr;
    std::array<ProcessPipe, 3> inherited;
    std::array<HANDLE, 3>      handleList{};
    std::vector<std::byte>     attributes;
    ScopeExit                  deleteAttributes([&]() noexcept {
        if (startup.lpAttributeList) {
            DeleteProcThreadAttributeList(startup.lpAttributeList);
        }
    });
    std::size_t                handleCount = 0;
    if (settings) {
        if (settings->environment_) {
            auto block = EnvironmentBlock(*settings->environment_);
            if (!block) {
                return block.GetError();
            }
            environment = std::move(block).GetValue();
            flags |= CREATE_UNICODE_ENVIRONMENT;
        }
        directory = settings->directory_ ? settings->directory_->c_str() : nullptr;
        std::array<HANDLE*, 3> slots{
            &startup.StartupInfo.hStdInput,
            &startup.StartupInfo.hStdOutput,
            &startup.StartupInfo.hStdError};
        constexpr std::array<DWORD, 3> kStandard{
            STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
        if (std::any_of(settings->streams_.begin(), settings->streams_.end(), [](auto handle) {
                return handle != kInheritProcessStream;
            })) {
            for (std::size_t index = 0; index < slots.size(); ++index) {
                const auto selected = settings->streams_[index];
                if (selected == kMergeProcessStream) {
                    *slots[index] = startup.StartupInfo.hStdOutput;
                    continue;
                }
                auto        handle = selected == kInheritProcessStream
                                         ? GetStdHandle(kStandard[index])
                                         : reinterpret_cast<HANDLE>(selected);
                ProcessPipe nullStream;
                if (!handle || handle == INVALID_HANDLE_VALUE) {
                    auto opened = OpenProcessNull(index == 0);
                    if (!opened) {
                        return opened.GetError();
                    }
                    nullStream = ProcessPipe(opened.GetValue());
                    handle     = reinterpret_cast<HANDLE>(nullStream.Get());
                }
                HANDLE     copy = nullptr;
                const auto self = GetCurrentProcess();
                if (!DuplicateHandle(self, handle, self, &copy, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
                    return LastProcessError();
                }
                inherited[index]          = ProcessPipe(reinterpret_cast<ProcessHandle>(copy));
                handleList[handleCount++] = copy;
                *slots[index]             = copy;
            }

            SIZE_T bytes = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
            if (bytes == 0) {
                return LastProcessError();
            }
            attributes.resize(bytes);
            auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
            if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes)) {
                return LastProcessError();
            }
            startup.lpAttributeList = list;
            if (!UpdateProcThreadAttribute(
                    list,
                    0,
                    PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                    handleList.data(),
                    handleCount * sizeof(HANDLE),
                    nullptr,
                    nullptr)) {
                return LastProcessError();
            }
            startup.StartupInfo.cb      = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            flags |= EXTENDED_STARTUPINFO_PRESENT;
        }
    }
    if (!CreateProcessW(
            program.c_str(),
            command.data(),
            nullptr,
            nullptr,
            handleCount != 0,
            flags,
            environment.empty() ? nullptr : environment.data(),
            directory,
            &startup.StartupInfo,
            &created)) {
        return LastProcessError();
    }
    return {};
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
 * @brief Resolve cmd.exe in the Windows system directory.
 * @return Absolute trusted command interpreter path or the system directory error.
 */
Result<std::filesystem::path, std::error_code> ProcessShellExecutable() {
    using ShellResult = Result<std::filesystem::path, std::error_code>;
    std::wstring directory(MAX_PATH, L'\0');
    for (;;) {
        const auto count =
            GetSystemDirectoryW(directory.data(), static_cast<UINT>(directory.size()));
        if (count == 0) {
            return ShellResult::Failure(LastProcessError());
        }
        if (count < directory.size()) {
            directory.resize(count);
            return ShellResult::Success(std::filesystem::path(std::move(directory)) / L"cmd.exe");
        }
        directory.resize(count);
    }
}

/**
 * @brief Start an explicit executable without inheriting the parent's process handles.
 * @param state Preallocated destination for the process handle and ID.
 * @param executable Resolved native absolute path.
 * @param arguments UTF-8 arguments validated by the common launcher.
 * @param settings Optional working directory, replacement environment and standard handles.
 * @return Success, command length error or a native startup error.
 * @throws std::bad_alloc If command line storage cannot be allocated.
 */
std::error_code LaunchNative(
    ProcessState&                     state,
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const ProcessLaunchSettings*      settings) {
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
    if (settings && settings->shell_command_) {
        // /S strips the outer pair without reinterpreting command quotes as CRT argument escapes.
        command.append(L" /D /S /C \"");
        command.append(Path::Detail::MakeNative(*settings->shell_command_).native());
        command.push_back(L'"');
        if (command.size() >= kCommandLineLimit) {
            return std::make_error_code(std::errc::argument_list_too_long);
        }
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
    PROCESS_INFORMATION created{};
    if (const auto error = CreateChild(program, command, settings, created)) {
        return error;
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
 * @param force Unused because both requests use TerminateProcess on Windows.
 * @return Success on acceptance or a native error.
 */
std::error_code TerminateNative(const ProcessState& state, [[maybe_unused]] bool force) noexcept {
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

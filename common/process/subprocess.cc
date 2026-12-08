/**
 * @file subprocess.cc
 * @brief Implements subprocess stream setup, concurrent transfers, timeouts and convenience APIs.
 */

#include "subprocess.h"
#include "process-pipe.h"
#include "process-state.h"
#include "../files/shutil/shutil.h"
#include "../files/util.h"
#include "../functional/scope-exit.h"
#include "../strings/utf8.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>

namespace XOS::Common::Subprocess {
namespace Detail {

/**
 * @brief Exclusive child and state retained across a communication timeout.
 */
struct PopenState {
    /**
     * @brief Owns the native child and cached exit status.
     */
    Process process_;
    /**
     * @brief Open parent endpoints in stdin, stdout, stderr order.
     */
    std::array<XOS::Common::Detail::ProcessPipe, 3> pipes_;
    /**
     * @brief Output capture retained when communication is interrupted.
     */
    CompletedProcess capture_;
    /**
     * @brief Pending input retained across retry calls.
     */
    std::string input_;
    /**
     * @brief Number of input bytes accepted so far.
     */
    std::size_t sent_ = 0;
    /**
     * @brief Marks that communication initialized its input.
     */
    bool started_ = false;
    /**
     * @brief Marks that capture and status have already been returned.
     */
    bool finished_ = false;
};

}  // namespace Detail

namespace {

namespace Native = XOS::Common::Detail;
using Started    = Result<Popen, std::error_code>;
using Captured   = Result<CompletedProcess, std::error_code>;
using RunResult  = Result<CompletedProcess, RunError>;
using ExitResult = Result<Process::ExitStatus, std::error_code>;

/**
 * @brief Return the ordinary invalid-input error for subprocess options.
 * @return Invalid-argument status.
 */
std::error_code Invalid() noexcept {
    return std::make_error_code(std::errc::invalid_argument);
}

/**
 * @brief Check a UTF-8 environment component before native conversion.
 * @param text Borrowed name or value.
 * @return True when the component is valid and contains no embedded terminator.
 */
bool ValidText(std::string_view text) noexcept {
    return text.find('\0') == text.npos && IsValidUtf8(text);
}

/**
 * @brief Convert CRLF and CR sequences to LF in a captured UTF-8 stream.
 * @param text Owned text to normalize without allocating.
 */
void NormalizeNewlines(std::string& text) noexcept {
    std::size_t output = 0;
    for (std::size_t input = 0; input < text.size(); ++input) {
        auto unit = text[input];
        if (unit == '\r') {
            if (input + 1 < text.size() && text[input + 1] == '\n') {
                ++input;
            }
            unit = '\n';
        }
        text[output++] = unit;
    }
    text.resize(output);
}

/**
 * @brief Search for an executable and report a missing program as a typed error.
 * @param executable Bare executable name.
 * @param path Optional search path override.
 * @return Resolved executable or a not-found error.
 */
Path::PathResult<std::filesystem::path> SearchProgram(
    const std::filesystem::path&    executable,
    std::optional<std::string_view> path = {}) {
    using Found   = Path::PathResult<std::filesystem::path>;
    auto searched = Shutil::Which(executable, 1, path);
    return searched ? Found::Success(std::move(*searched))
                    : Found::Failure(std::make_error_code(std::errc::no_such_file_or_directory));
}

/**
 * @brief Resolve a path or a bare program name for launch.
 * @param executable Borrowed program name or path.
 * @param options Options supplying a child directory and environment.
 * @return Executable path or a validation or lookup error.
 */
Path::PathResult<std::filesystem::path> FindProgram(
    const std::filesystem::path& executable,
    const Options&               options) {
    using Found = Path::PathResult<std::filesystem::path>;
    if (!IsValidFilePath(executable)) {
        return Found::Failure(Invalid());
    }
    if (executable.has_parent_path() || executable.is_absolute()) {
#ifdef _WIN32
        // Win32 resolves an explicit relative executable in the parent, even with a child cwd.
        return Found::Success(executable);
#else
        return Found::Success(
            options.directory_.empty() || executable.is_absolute()
                ? executable
                : options.directory_ / executable);
#endif
    }
    if (options.directory_.empty() && !options.environment_) {
        return SearchProgram(executable);
    }

    std::optional<std::string_view> search;
#ifndef _WIN32
    if (options.environment_) {
        const auto path = options.environment_->find("PATH");
        search =
            path == options.environment_->end() ? "/bin:/usr/bin" : std::string_view(path->second);
    }
    // Relative PATH entries are interpreted from the child's working directory.
    if (!options.directory_.empty()) {
        if (!search) {
            const auto* inherited = std::getenv("PATH");
            search                = inherited ? inherited : "/bin:/usr/bin";
        }
        std::string path;
        auto        entries = *search;
        for (;;) {
            const auto                  separator = entries.find(':');
            const auto                  entry     = entries.substr(0, separator);
            const std::filesystem::path base(entry);
            if (!path.empty()) {
                path.push_back(':');
            }
            path.append((base.is_absolute() ? base : options.directory_ / base).native());
            if (separator == entries.npos) {
                break;
            }
            entries.remove_prefix(separator + 1);
        }
        return SearchProgram(executable, path);
    }
#endif
    return SearchProgram(executable, search);
}

/**
 * @brief Read at most one chunk to keep stderr and stdin from starving.
 * @param pipe Parent read endpoint, closed when EOF is observed.
 * @param output Captured output associated with this endpoint.
 * @param progress Updated when bytes or EOF are observed.
 * @return Empty status or the first terminal read error.
 */
std::error_code
CaptureChunk(Native::ProcessPipe& pipe, std::optional<std::string>& output, bool& progress) {
    if (!pipe) {
        return {};
    }
    std::array<char, 16384> chunk;
    const auto              read = Native::ReadProcessStream(pipe.Get(), chunk);
    if (!read) {
        return read.GetError() == std::errc::resource_unavailable_try_again ? std::error_code{}
                                                                            : read.GetError();
    }
    progress = true;
    if (read.GetValue() == 0) {
        pipe.Close();
    } else {
        output->append(chunk.data(), read.GetValue());
    }
    return {};
}

/**
 * @brief Advance the pending stdin transfer or close it to signal EOF.
 * @param state Child communication state.
 * @param progress Updated when bytes are accepted or stdin closes.
 * @return Empty status or the first terminal write error.
 */
std::error_code SendChunk(Detail::PopenState& state, bool& progress) noexcept {
    auto& pipe = state.pipes_[0];
    if (!pipe) {
        return {};
    }
    constexpr std::size_t kChunk = 16384;
    if (state.sent_ != state.input_.size()) {
        const std::string_view remaining(
            state.input_.data() + state.sent_, state.input_.size() - state.sent_);
        const auto write = Native::WriteProcessStream(pipe.Get(), remaining.substr(0, kChunk));
        if (!write) {
            if (write.GetError() == std::errc::resource_unavailable_try_again) {
                return {};
            }
            if (write.GetError() != std::errc::broken_pipe) {
                return write.GetError();
            }
            // A child may intentionally exit or stop reading before consuming all input.
            pipe.Close();
            progress = true;
            return {};
        }
        state.sent_ += write.GetValue();
        progress |= write.GetValue() != 0;
    }
    if (state.sent_ == state.input_.size()) {
        pipe.Close();
        progress = true;
    }
    return {};
}

}  // namespace

/**
 * @brief Validate user options, allocate child endpoints and launch the process.
 * @param executable Executable name or path.
 * @param arguments Borrowed UTF-8 arguments.
 * @param options Borrowed stream, environment and directory settings.
 * @return Started session or a typed setup failure.
 */
Started Popen::Start(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const Options&                    options) {
    return StartConfigured(executable, arguments, options, {});
}

/**
 * @brief Select explicit shell execution for a trusted command string.
 * @param command UTF-8 command source.
 * @param options Borrowed child settings.
 * @return Started shell or a typed error.
 */
Started Popen::StartShell(std::string_view command, const Options& options) {
    return StartConfigured({}, {}, options, command);
}

/**
 * @brief Prepare launch and stream options for an executable or a shell.
 * @param executable Program path for direct execution.
 * @param arguments Borrowed arguments following the program name.
 * @param options Borrowed environment, working directory and redirect options.
 * @param command Trusted shell command, if explicitly selected.
 * @return Child owner or first setup error.
 */
Started Popen::StartConfigured(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const Options&                    options,
    std::optional<std::string_view>   command) {
    if (const auto error = Native::CheckProcessLaunch()) {
        return Started::Failure(error);
    }
    if (options.stdin_ == Redirect::STDOUT || options.stdout_ == Redirect::STDOUT ||
        (!options.directory_.empty() && !IsValidFilePath(options.directory_)) ||
        (command && !ValidText(*command))) {
        return Started::Failure(Invalid());
    }
    if (options.environment_) {
        for (const auto& [name, value] : *options.environment_) {
            if (name.empty() || name.find('=') != name.npos || !ValidText(name) ||
                !ValidText(value)) {
                return Started::Failure(Invalid());
            }
        }
    }
    try {
        const auto program =
            command ? Native::ProcessShellExecutable() : FindProgram(executable, options);
        if (!program) {
            return Started::Failure(program.GetError());
        }
        auto                          state = std::make_unique<Detail::PopenState>();
        Native::ProcessLaunchSettings settings;
        settings.directory_     = options.directory_.empty() ? nullptr : &options.directory_;
        settings.environment_   = options.environment_;
        settings.shell_command_ = command;
        std::array<Native::ProcessPipe, 3> child;
        const std::array redirects{options.stdin_, options.stdout_, options.stderr_};
        for (std::size_t index = 0; index < redirects.size(); ++index) {
            if ((redirects[index] == Redirect::FILE) != options.file_handles_[index].has_value()) {
                return Started::Failure(Invalid());
            }
            switch (redirects[index]) {
            case Redirect::INHERIT: break;
            case Redirect::PIPE:    {
                auto pair = Native::OpenProcessPipe(index != 0);
                if (!pair) {
                    return Started::Failure(pair.GetError());
                }
                state->pipes_[index]     = Native::ProcessPipe(pair.GetValue()[0]);
                child[index]             = Native::ProcessPipe(pair.GetValue()[1]);
                settings.streams_[index] = child[index].Get();
                break;
            }
            case Redirect::DEVNULL: {
                auto handle = Native::OpenProcessNull(index == 0);
                if (!handle) {
                    return Started::Failure(handle.GetError());
                }
                child[index]             = Native::ProcessPipe(handle.GetValue());
                settings.streams_[index] = child[index].Get();
                break;
            }
            case Redirect::FILE: {
                const auto handle = Native::DuplicateProcessStream(*options.file_handles_[index]);
                if (!handle) {
                    return Started::Failure(handle.GetError());
                }
                child[index]             = Native::ProcessPipe(handle.GetValue());
                settings.streams_[index] = child[index].Get();
                break;
            }
            case Redirect::STDOUT: settings.streams_[index] = Native::kMergeProcessStream; break;
            default:               return Started::Failure(Invalid());
            }
        }
        if (state->pipes_[1]) {
            state->capture_.stdout_.emplace();
        }
        if (state->pipes_[2]) {
            state->capture_.stderr_.emplace();
        }
        // Reuse the platform's normal spawn when no extra child setup is necessary.
        const auto configured =
            settings.directory_ || settings.environment_ || command ||
            std::any_of(settings.streams_.begin(), settings.streams_.end(), [](auto stream) {
                return stream != Native::kInheritProcessStream;
            });
        auto launched = Process::LaunchConfigured(
            program.GetValue(), arguments, configured ? &settings : nullptr);
        if (!launched) {
            return Started::Failure(launched.GetError());
        }
        state->process_ = std::move(launched).GetValue();
        return Started::Success(Popen(std::move(state)));
    } catch (const std::filesystem::filesystem_error& error) {
        return Started::Failure(error.code());
    }
}

/**
 * @brief Take ownership of a prepared subprocess session.
 * @param state Process resources and stream endpoints.
 */
Popen::Popen(std::unique_ptr<Detail::PopenState> state) noexcept : state_(std::move(state)) {
}

/**
 * @brief Transfer ownership of the session.
 * @param other Owner to consume.
 */
Popen::Popen(Popen&& other) noexcept = default;

/**
 * @brief Replace the current session by transferring another.
 * @param other Owner to consume.
 * @return This object.
 */
Popen& Popen::operator=(Popen&& other) noexcept = default;

/**
 * @brief Release pipes and child ownership.
 */
Popen::~Popen() = default;

/**
 * @brief Read the native child identifier.
 * @return Child identifier, or zero on a moved-from session.
 */
Process::Id Popen::GetId() const noexcept {
    return state_ ? state_->process_.GetId() : 0;
}

/**
 * @brief Probe child completion using an immediate wait deadline.
 * @return Status or an empty result if the child is running.
 */
Result<std::optional<Process::ExitStatus>, std::error_code> Popen::Poll() noexcept {
    using Polled      = Result<std::optional<Process::ExitStatus>, std::error_code>;
    const auto result = Wait(Deadline(Deadline::Clock::now()));
    if (result) {
        return Polled::Success(result.GetValue());
    }
    return result.GetError() == std::errc::timed_out ? Polled::Success(std::nullopt)
                                                     : Polled::Failure(result.GetError());
}

/**
 * @brief Delegate child status observation to Process.
 * @param deadline Optional absolute wait deadline.
 * @return Exit status or a typed wait error.
 */
ExitResult Popen::Wait(std::optional<Deadline> deadline) noexcept {
    if (!state_) {
        return ExitResult::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    return deadline ? state_->process_.WaitUntil(*deadline) : state_->process_.Wait();
}

/**
 * @brief Request immediate native termination of the owned child.
 * @return Native termination result.
 */
Result<void, std::error_code> Popen::Kill() noexcept {
    using Status = Result<void, std::error_code>;
    return state_ ? state_->process_.Terminate()
                  : Status::Failure(std::make_error_code(std::errc::bad_file_descriptor));
}

/**
 * @brief Ask the operating system to terminate the child normally.
 * @return Native termination status.
 */
Result<void, std::error_code> Popen::Terminate() noexcept {
    using Status = Result<void, std::error_code>;
    return state_ ? state_->process_.SignalExit(false)
                  : Status::Failure(std::make_error_code(std::errc::bad_file_descriptor));
}

/**
 * @brief Read available child standard output.
 * @param output Borrowed destination bytes.
 * @return Transfer result or a missing-stream error.
 */
Native::ProcessTransfer Popen::ReadStdout(std::span<char> output) noexcept {
    return state_ && state_->pipes_[1] ? Native::ReadProcessStream(state_->pipes_[1].Get(), output)
                                       : Native::ProcessTransfer::Failure(
                                             std::make_error_code(std::errc::bad_file_descriptor));
}

/**
 * @brief Read available child standard error.
 * @param output Borrowed destination bytes.
 * @return Transfer result or a missing-stream error.
 */
Native::ProcessTransfer Popen::ReadStderr(std::span<char> output) noexcept {
    return state_ && state_->pipes_[2] ? Native::ReadProcessStream(state_->pipes_[2].Get(), output)
                                       : Native::ProcessTransfer::Failure(
                                             std::make_error_code(std::errc::bad_file_descriptor));
}

/**
 * @brief Write to the child standard input pipe.
 * @param input Borrowed bytes.
 * @return Transfer result or a missing-stream error.
 */
Native::ProcessTransfer Popen::WriteStdin(std::string_view input) noexcept {
    return state_ && state_->pipes_[0] ? Native::WriteProcessStream(state_->pipes_[0].Get(), input)
                                       : Native::ProcessTransfer::Failure(
                                             std::make_error_code(std::errc::bad_file_descriptor));
}

/**
 * @brief Release stdin and allow the child to observe EOF.
 */
void Popen::CloseStdin() noexcept {
    if (state_) {
        state_->pipes_[0].Close();
    }
}

/**
 * @brief Pump child standard streams with bounded nonblocking operations.
 * @param input Optional initial stdin bytes.
 * @param deadline Absolute limit, retained only for the duration of this call.
 * @return Final capture or an error with communication state still held by this owner.
 */
Captured Popen::Communicate(
    std::optional<std::string_view> input,
    std::optional<Deadline>         deadline) {
    if (!state_) {
        return Captured::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    auto& state = *state_;
    if (state.finished_ || (input && (state.started_ || !state.pipes_[0]))) {
        return Captured::Failure(Invalid());
    }
    if (input) {
        state.input_.assign(*input);
    }
    state.started_ = true;
    while (state.pipes_[0] || state.pipes_[1] || state.pipes_[2]) {
        bool progress = false;
        if (const auto error = CaptureChunk(state.pipes_[1], state.capture_.stdout_, progress)) {
            return Captured::Failure(error);
        }
        if (const auto error = CaptureChunk(state.pipes_[2], state.capture_.stderr_, progress)) {
            return Captured::Failure(error);
        }
        if (const auto error = SendChunk(state, progress)) {
            return Captured::Failure(error);
        }
        if (state.pipes_[0] || state.pipes_[1] || state.pipes_[2]) {
            if (deadline && deadline->IsExpired()) {
                return Captured::Failure(std::make_error_code(std::errc::timed_out));
            }
            if (!progress) {
                const std::array endpoints{
                    state.pipes_[0].Get(), state.pipes_[1].Get(), state.pipes_[2].Get()};
                if (const auto error = Native::WaitForProcessStreams(endpoints, deadline)) {
                    return Captured::Failure(error);
                }
            }
        }
    }
    const auto status = Wait(deadline);
    if (!status) {
        return Captured::Failure(status.GetError());
    }
    state.capture_.status_ = status.GetValue();
    state.finished_        = true;
    return Captured::Success(std::move(state.capture_));
}

/**
 * @brief Start, pump and reap a child under synchronous subprocess rules.
 * @param executable Program name or path.
 * @param arguments Borrowed arguments.
 * @param options Launch, input, capture and timeout settings.
 * @return Complete output or structured failure, including partial capture when available.
 */
RunResult Run(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const RunOptions&                 options) {
    return Popen::RunConfigured(executable, arguments, options, {});
}

/**
 * @brief Run a command through the native shell and apply normal capture and timeout rules.
 * @param command Trusted UTF-8 shell source.
 * @param options Borrowed run settings.
 * @return Completed shell process or a typed failure.
 */
RunResult RunShell(std::string_view command, const RunOptions& options) {
    return Popen::RunConfigured({}, {}, options, command);
}

/**
 * @brief Run either launch mode through the same synchronous communication path.
 * @param executable Program path for direct execution.
 * @param arguments Borrowed direct child arguments.
 * @param options Borrowed run settings.
 * @param command Explicit shell command, when requested.
 * @return Completed status and output, or a structured failure.
 */
RunResult Popen::RunConfigured(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const RunOptions&                 options,
    std::optional<std::string_view>   command) {
    auto launch = options.launch_;
    if ((options.input_ && launch.stdin_ != Redirect::INHERIT) ||
        (options.capture_output_ &&
         (launch.stdout_ != Redirect::INHERIT || launch.stderr_ != Redirect::INHERIT))) {
        return RunResult::Failure({.code_ = Invalid()});
    }
    auto input = options.input_;
    if (options.text_ && input && !IsValidUtf8(*input)) {
        return RunResult::Failure(
            {.code_ = std::make_error_code(std::errc::illegal_byte_sequence)});
    }
#ifdef _WIN32
    std::string nativeInput;
    if (options.text_ && input && input->find('\n') != input->npos) {
        nativeInput.reserve(input->size());
        for (const char unit : *input) {
            if (unit == '\n') {
                nativeInput.push_back('\r');
            }
            nativeInput.push_back(unit);
        }
        input = nativeInput;
    }
#endif
    if (options.input_) {
        launch.stdin_ = Redirect::PIPE;
    }
    if (options.capture_output_) {
        launch.stdout_ = Redirect::PIPE;
        launch.stderr_ = Redirect::PIPE;
    }
    auto started = StartConfigured(executable, arguments, launch, command);
    if (!started) {
        return RunResult::Failure({.code_ = started.GetError()});
    }
    auto&     child = started.GetValue();
    ScopeExit reap([&]() noexcept {
        child.CloseStdin();
        if (child.Kill()) {
            static_cast<void>(child.Wait());
        }
    });
    auto      communicated = child.Communicate(
        input, options.timeout_ ? std::optional(Deadline::After(*options.timeout_)) : std::nullopt);
    if (!communicated) {
        child.CloseStdin();
        std::optional<Process::ExitStatus> status;
        if (child.Kill()) {
            if (const auto completed = child.Wait()) {
                status = completed.GetValue();
                reap.Release();
            }
        }
        auto& capture = child.state_->capture_;
        return RunResult::Failure(
            {.code_   = communicated.GetError(),
             .status_ = status,
             .stdout_ = std::move(capture.stdout_),
             .stderr_ = std::move(capture.stderr_)});
    }
    reap.Release();
    auto& value = communicated.GetValue();
    if (options.text_) {
        if ((value.stdout_ && !IsValidUtf8(*value.stdout_)) ||
            (value.stderr_ && !IsValidUtf8(*value.stderr_))) {
            return RunResult::Failure(
                {.code_   = std::make_error_code(std::errc::illegal_byte_sequence),
                 .status_ = value.status_,
                 .stdout_ = std::move(value.stdout_),
                 .stderr_ = std::move(value.stderr_)});
        }
        if (value.stdout_) {
            NormalizeNewlines(*value.stdout_);
        }
        if (value.stderr_) {
            NormalizeNewlines(*value.stderr_);
        }
    }
    if (options.check_ && value.ReturnCode() != 0) {
        return RunResult::Failure(
            {.code_   = MakeError(Errc::CHILD_FAILED),
             .status_ = value.status_,
             .stdout_ = std::move(value.stdout_),
             .stderr_ = std::move(value.stderr_)});
    }
    return RunResult::Success(std::move(value));
}

/**
 * @brief Execute the child and return only its numeric return code.
 * @param executable Program name or path.
 * @param arguments Borrowed child arguments.
 * @param options Execution options.
 * @return Child return code or structured failure.
 */
Result<std::int64_t, RunError> Call(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const RunOptions&                 options) {
    using Called = Result<std::int64_t, RunError>;
    auto result  = Run(executable, arguments, options);
    return result ? Called::Success(result.GetValue().ReturnCode())
                  : Called::Failure(std::move(result).GetError());
}

/**
 * @brief Require the command to complete normally with code zero.
 * @param executable Program name or path.
 * @param arguments Borrowed child arguments.
 * @param options Execution options.
 * @return Zero or structured failure.
 */
Result<std::int64_t, RunError> CheckCall(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const RunOptions&                 options) {
    auto checked   = options;
    checked.check_ = true;
    return Call(executable, arguments, checked);
}

/**
 * @brief Capture stdout and require a successful child exit.
 * @param executable Program name or path.
 * @param arguments Borrowed child arguments.
 * @param options Execution options with the default stdout redirect.
 * @return Owned stdout bytes or structured failure.
 */
Result<std::string, RunError> CheckOutput(
    const std::filesystem::path&      executable,
    std::span<const std::string_view> arguments,
    const RunOptions&                 options) {
    using Output = Result<std::string, RunError>;
    if (options.launch_.stdout_ != Redirect::INHERIT || options.capture_output_) {
        return Output::Failure({.code_ = Invalid()});
    }
    auto checked            = options;
    checked.launch_.stdout_ = Redirect::PIPE;
    checked.check_          = true;
    auto result             = Run(executable, arguments, checked);
    return result ? Output::Success(std::move(*result.GetValue().stdout_))
                  : Output::Failure(std::move(result).GetError());
}

}  // namespace XOS::Common::Subprocess

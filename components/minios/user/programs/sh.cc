/**
 * @file sh.cc
 * @brief Small userspace shell for static programs, pipelines and file redirection.
 */

#include "kernel/text.h"
#include "user/include/ctype.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/glob.h"
#include "user/include/poll.h"
#include "user/include/spawn.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/include/sys/ioctl.h"
#include "user/include/sys/wait.h"
#include "user/program-io.h"
#include "user/shell/jobs.h"

namespace {

using XOS::MiniOS::Detail::MatchesText;
using XOS::MiniOS::User::Print;
using XOS::MiniOS::User::WriteAll;

using namespace XOS::MiniOS::User::Shell;
constexpr unsigned kWords = 12;
constexpr size_t   kLine  = 256;

/**
 * @brief One parsed program invocation and its optional file redirections.
 */
struct Command {
    /**
     * @brief Terminated arguments borrowing lexer storage or expanded path strings.
     */
    char* args_[kWords + 1];

    /**
     * @brief Optional path supplying standard input.
     */
    char* input_;

    /**
     * @brief Optional path receiving standard output.
     */
    char* output_;

    /**
     * @brief Non-null argument count.
     */
    unsigned count_;

    /**
     * @brief True for >> instead of >.
     */
    bool append_;

#if MINIOS_MODULE_glob
    /**
     * @brief Owns expanded argument strings until execution or a parse failure.
     */
    glob_t matches_;

    /**
     * @brief Releases all expansions including any discarded by a later syntax error.
     */
    ~Command() noexcept {
        if (matches_.gl_pathv) {
            globfree(&matches_);
        }
    }
#endif
};

/**
 * @brief Copies words and string literals out of the borrowed input line.
 */
class Lexer {
public:

    /**
     * @brief Binds bounded input and independent writable token storage.
     * @param input Borrowed NUL-terminated command line.
     * @param storage Writable array with room for all lexer output.
     * @param status Exit status of the previous pipeline.
     * @param expand False when the shell has disabled pathname expansion.
     */
    Lexer(const char* input, char (&storage)[kLine * 2], unsigned status, bool expand) noexcept
        : input_(input),
          output_(storage),
          end_(storage + sizeof(storage)),
          status_(status),
          expand_(expand) {
    }

    /**
     * @brief Finds the next non-blank byte without consuming it.
     * @return Operator, word start, or NUL at end.
     */
    char Next() noexcept {
        while (*input_ == ' ' || *input_ == '\t') {
            ++input_;
        }
        return *input_ == '#' ? '\0' : *input_;
    }

    /**
     * @brief Consumes one known non-NUL operator.
     */
    void Advance() noexcept {
        ++input_;
    }

    /**
     * @brief Consumes a second contiguous greater-than sign.
     * @return True for append redirection.
     */
    bool ConsumeAppend() noexcept {
        if (*input_ != '>') {
            return false;
        }
        ++input_;
        return true;
    }

    /**
     * @brief Reads one word with optional quoted parts and escaped characters.
     * @param pattern Optional buffer of twice the token arena size for quoted pattern bytes.
     * @return Borrowed decoded token or null on a missing word or syntax error.
     */
    char* Word(char* pattern = nullptr) noexcept {
        const char next = Next();
        if (next == '\0' || next == '|' || next == '<' || next == '>' || next == '&') {
            return nullptr;
        }

        char* encoded = pattern;
        bool  magic   = false;
        char* word    = output_;
        char  quote   = '\0';
        while (*input_ != '\0') {
            char byte = *input_;
            if (quote == '\0' && (byte == ' ' || byte == '\t' || byte == '|' || byte == '<' ||
                                  byte == '>' || byte == '&')) {
                break;
            }
            ++input_;
            if ((byte == '\'' || byte == '"') && (quote == '\0' || quote == byte)) {
                quote = quote == '\0' ? byte : '\0';
                continue;
            }
            if (byte == '$' && quote != '\'') {
                const bool braced = input_[0] == '{' && input_[1] == '?' && input_[2] == '}';
                if (*input_ == '?' || braced) {
                    input_ += braced ? 3 : 1;
                    const char* start = output_;
                    if (!AppendStatus()) {
                        return nullptr;
                    }
                    if (encoded) {
                        while (start < output_) {
                            *encoded++ = *start++;
                        }
                    }
                    continue;
                }
            }
            bool literal = quote != '\0';
            if (byte == '\\' && quote != '\'') {
                if (*input_ == '\0') {
                    return nullptr;
                }
                if (quote != '"' || *input_ == '"' || *input_ == '$' || *input_ == '\\' ||
                    *input_ == '`') {
                    byte = *input_++;
                }
                literal = true;
            }
            if (output_ == end_) {
                return nullptr;
            }
            if (encoded) {
                /*
                 * Keep quote removal independent of expansion. A word with
                 * no matches must retain exactly its decoded literal spelling.
                 */
                if (literal && byte != '/') {
                    *encoded++ = '\\';
                }
                magic |= !literal && (byte == '*' || byte == '?' || byte == '[');
                *encoded++ = byte;
            }
            *output_++ = byte;
        }
        if (quote != '\0' || output_ == end_) {
            return nullptr;
        }
        *output_++ = '\0';
        if (pattern) {
            *(magic ? encoded : pattern) = '\0';
        }
        return word;
    }

    /**
     * @brief Expands unquoted operators after parameter expansion for one argument.
     * @param command Pipeline stage retaining the completed argument vector.
     * @return False on syntax, allocation or argument capacity failure.
     */
    bool Argument(Command& command) noexcept {
#if !MINIOS_MODULE_glob
        static_cast<void>(expand_);
        char* word = Word(nullptr);
        if (!word || command.count_ == kWords) {
            return false;
        }
        command.args_[command.count_++] = word;
        return true;
#else
        char  pattern[kLine * 4];
        char* word = Word(expand_ ? pattern : nullptr);
        if (!word || command.count_ == kWords) {
            return false;
        }
        auto&        matches = command.matches_;
        const size_t start   = matches.gl_pathc;
        const int    result  = expand_ && *pattern
                                   ? glob(pattern, start ? GLOB_APPEND : 0, nullptr, &matches)
                                   : GLOB_NOMATCH;
        if (result == GLOB_NOMATCH) {
            command.args_[command.count_++] = word;
            return true;
        }
        if (result || matches.gl_pathc - start > kWords - command.count_) {
            return false;
        }
        for (size_t i = start; i < matches.gl_pathc; ++i) {
            command.args_[command.count_++] = matches.gl_pathv[i];
        }
        return true;
#endif
    }

private:

    /**
     * @brief Next byte in the read-only command line.
     */
    const char* input_;

    /**
     * @brief Next free byte in the token arena.
     */
    char* output_;

    /**
     * @brief Exclusive bound on writable bytes.
     */
    char* end_;

    /**
     * @brief Last completed pipeline status shared by all words on this line.
     */
    unsigned status_;

    /**
     * @brief Whether unquoted patterns may invoke the directory scanner.
     */
    bool expand_;

    /**
     * @brief Expands the special question-mark parameter in decimal.
     * @return False if the writable token arena is exhausted.
     */
    bool AppendStatus() noexcept {
        char     digits[10];
        unsigned count = 0;
        unsigned value = status_;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value);

        if (static_cast<size_t>(end_ - output_) <= count) {
            return false;
        }
        while (count) {
            *output_++ = digits[--count];
        }
        return true;
    }
};

/**
 * @brief Parses a bounded pipeline with optional per-stage redirections.
 * @param lexer Command line reader.
 * @param stages Writable command records.
 * @param background Set when an unquoted ampersand terminates the pipeline.
 * @return Number of stages, zero for blank input, or -1 for malformed input.
 */
int Parse(Lexer& lexer, Command (&stages)[kStages], bool& background) noexcept {
    if (lexer.Next() == '\0') {
        return 0;
    }
    unsigned stage = 0;
    for (char token; (token = lexer.Next()) != '\0';) {
        Command& command = stages[stage];
        if (token == '|') {
            if (command.count_ == 0 || stage + 1 == kStages) {
                return -1;
            }
            lexer.Advance();
            ++stage;
        } else if (token == '&') {
            lexer.Advance();
            if (lexer.Next() != '\0') {
                return -1;
            }
            background = true;
        } else if (token == '<' || token == '>') {
            lexer.Advance();
            const bool append = token == '>' && lexer.ConsumeAppend();
            char*      target = lexer.Word();
            if (target == nullptr) {
                return -1;
            }
            if (token == '<') {
                command.input_ = target;
            } else {
                command.output_ = target;
                command.append_ = append;
            }
        } else if (!lexer.Argument(command)) {
            return -1;
        }
    }
    return stages[stage].count_ == 0 ? -1 : static_cast<int>(stage + 1);
}

/**
 * @brief Reports a shell error on standard error.
 * @param text Short context string.
 * @param error POSIX error, or zero when no value is available.
 */
void Report(const char* text, int error = 0) noexcept {
    static_cast<void>(Print(STDERR_FILENO, "sh: "));
    static_cast<void>(Print(STDERR_FILENO, text));
    if (error != 0) {
        static_cast<void>(Print(STDERR_FILENO, " (errno "));
        static_cast<void>(XOS::MiniOS::User::PrintCount(STDERR_FILENO, error));
        static_cast<void>(Print(STDERR_FILENO, ")"));
    }
    static_cast<void>(Print(STDERR_FILENO, "\n"));
}

/**
 * @brief Spawns one stage with inherited pipes and optional child-side file actions.
 * @param program Parsed command.
 * @param input Previous pipe read descriptor or -1.
 * @param output Following pipe write descriptor or -1.
 * @param environment Pointer vector inherited from the shell.
 * @param pid Writable child ID.
 * @return Zero or a positive error.
 */
int SpawnStage(
    const Command& program,
    int            input,
    int            output,
    char**         environment,
    pid_t&         pid) noexcept {
    posix_spawn_file_actions_t actions;
    int                        status = posix_spawn_file_actions_init(&actions);
    if (status == 0 && input >= 0) {
        status = posix_spawn_file_actions_adddup2(&actions, input, STDIN_FILENO);
    }
    if (status == 0 && output >= 0) {
        status = posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    }
    if (status == 0 && program.input_ != nullptr) {
        status =
            posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, program.input_, O_RDONLY, 0);
    }
    if (status == 0 && program.output_ != nullptr) {
        const int flags = O_WRONLY | O_CREAT | (program.append_ ? O_APPEND : O_TRUNC);
        status =
            posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, program.output_, flags, 0644);
    }
    if (status == 0) {
        status =
            posix_spawnp(&pid, program.args_[0], &actions, nullptr, program.args_, environment);
    }
    static_cast<void>(posix_spawn_file_actions_destroy(&actions));
    return status;
}

/**
 * @brief Redirects an inherited terminal or pipe descriptor inside a forked child.
 * @param target Standard descriptor being replaced.
 * @param source Previous or next pipeline descriptor, or -1 when absent.
 * @param path Explicit redirection path, or null to use the pipe or inherited descriptor.
 * @param flags Open flags for an explicit path.
 * @return Zero or the saved POSIX error.
 */
int Redirect(int target, int source, const char* path, int flags) noexcept {
    if (path != nullptr) {
        source = open(path, flags, 0644);
        if (source < 0) {
            return errno;
        }
    }
    if (source < 0 || source == target) {
        return 0;
    }

    const int error = dup2(source, target) < 0 ? errno : 0;
    if (path != nullptr) {
        static_cast<void>(close(source));
    }
    return error;
}

/**
 * @brief Waits for the parent to establish the process group and foreground terminal.
 * @param program Command with borrowed paths and arguments.
 * @param input Previous pipeline descriptor, or -1.
 * @param output Following pipeline descriptor, or -1.
 * @param release Shared EOF gate controlled by the shell.
 * @param ready Shared pipe that reports each child's installed signal dispositions.
 */
[[noreturn]] void StartChild(
    const Command& program,
    int            input,
    int            output,
    const int (&release)[2],
    const int (&ready)[2]) noexcept {
    static_cast<void>(close(release[1]));
    static_cast<void>(close(ready[0]));
    ResetJobSignals();
    if (!WriteAll(ready[1], "R", 1)) {
        _exit(126);
    }
    static_cast<void>(close(ready[1]));

    /*
     * EOF releases every stage only after all stages have joined the group.
     */
    char byte;
    if (read(release[0], &byte, 1) != 0) {
        _exit(126);
    }
    static_cast<void>(close(release[0]));

    int error = Redirect(STDIN_FILENO, input, program.input_, O_RDONLY);
    if (error == 0) {
        const int flags = O_WRONLY | O_CREAT | (program.append_ ? O_APPEND : O_TRUNC);
        error           = Redirect(STDOUT_FILENO, output, program.output_, flags);
    }
    if (error != 0) {
        Report(program.args_[0], error);
        _exit(1);
    }

    static_cast<void>(execvp(program.args_[0], program.args_));
    error = errno;
    Report(program.args_[0], error);
    _exit(error == ENOENT || error == ENOTDIR ? 127 : 126);
}

/**
 * @brief Forks the whole pipeline into its own process group while holding the release gate.
 * @param job Reserved table slot.
 * @param stages Parsed pipeline.
 * @param count Number of stages.
 * @param pipes Data pipes between pipeline stages.
 * @param release Shared startup gate.
 * @param ready Shared child-ready notification pipe.
 * @return Zero or the saved POSIX error.
 */
int ForkPipeline(
    Job& job,
    const Command (&stages)[kStages],
    unsigned count,
    const int (&pipes)[kStages - 1][2],
    const int (&release)[2],
    const int (&ready)[2]) noexcept {
    for (unsigned index = 0; index < count; ++index) {
        const int   input  = index == 0 ? -1 : pipes[index - 1][0];
        const int   output = index + 1 == count ? -1 : pipes[index][1];
        const pid_t child  = fork();
        if (child < 0) {
            return errno;
        }
        if (child == 0) {
            StartChild(stages[index], input, output, release, ready);
        }
        if (index == 0) {
            job.group_ = child;
        }
        job.children_[job.count_++] = child;
        if (setpgid(child, job.group_) != 0) {
            return errno;
        }
    }
    return 0;
}

/**
 * @brief Listens for one readiness byte from each newly forked stage.
 * @param fd Read end of the startup notification pipe.
 * @param count Expected stage count.
 * @return Zero or a POSIX failure if a child died before becoming ready.
 */
int AwaitChildren(int fd, unsigned count) noexcept {
    unsigned ready = 0;
    while (ready < count) {
        char          bytes[kStages];
        const ssize_t amount = read(fd, bytes, count - ready);
        if (amount < 0 && errno == EINTR) {
            continue;
        }
        if (amount <= 0) {
            return amount == 0 ? ECHILD : errno;
        }
        ready += static_cast<unsigned>(amount);
    }
    return 0;
}

/**
 * @brief Kills and collects a partially launched pipeline before its gate can release.
 * @param job Reserved slot containing each forked child.
 */
void AbortJob(Job& job) noexcept {
    for (unsigned index = 0; index < job.count_; ++index) {
        static_cast<void>(kill(job.children_[index], SIGKILL));
    }
    for (unsigned index = 0; index < job.count_; ++index) {
        while (waitpid(job.children_[index], nullptr, 0) < 0 && errno == EINTR) {
        }
    }
    ReleaseJob(job);
}

/**
 * @brief Closes the shell's copies of initialized pipeline descriptors.
 * @param pipes Data pipes.
 * @param count Number of initialized pipe pairs.
 */
void ClosePipes(const int (&pipes)[kStages - 1][2], unsigned count) noexcept {
    for (unsigned index = 0; index < count; ++index) {
        static_cast<void>(close(pipes[index][0]));
        static_cast<void>(close(pipes[index][1]));
    }
}

/**
 * @brief Starts a gated job and waits only when it is foreground.
 * @param stages Parsed pipeline.
 * @param count Number of stages.
 * @param pipes Ready data pipes. This function closes the parent's ends.
 * @param line Original command text for the jobs listing.
 * @param background Whether the shell should retain its foreground terminal.
 * @return Program or shell error status.
 */
int RunJob(
    const Command (&stages)[kStages],
    unsigned count,
    const int (&pipes)[kStages - 1][2],
    const char* line,
    bool        background) noexcept {
    Job* job = ReserveJob(line);
    if (job == nullptr) {
        ClosePipes(pipes, count - 1);
        Report("job table is full");
        return 1;
    }

    int release[2] = {-1, -1};
    int ready[2]   = {-1, -1};
    int error      = pipe2(release, O_CLOEXEC) == 0 && pipe2(ready, O_CLOEXEC) == 0
                         ? ForkPipeline(*job, stages, count, pipes, release, ready)
                         : errno;
    ClosePipes(pipes, count - 1);
    static_cast<void>(close(release[0]));
    static_cast<void>(close(ready[1]));
    if (error == 0) {
        error = AwaitChildren(ready[0], count);
    }
    static_cast<void>(close(ready[0]));
    if (error == 0 && !background && !GiveTerminal(*job)) {
        error = errno;
    }
    if (error != 0) {
        AbortJob(*job);
        static_cast<void>(close(release[1]));
        Report("start pipeline", error);
        return 1;
    }
    if (background) {
        PrintStarted(*job);
    }
    static_cast<void>(close(release[1]));
    return background ? 0 : WaitForeground(*job);
}

/**
 * @brief Spawns all pipeline stages before waiting, dropping unused descriptors on error.
 * @param stages Parsed commands in pipeline order.
 * @param environment Environment passed to spawned children.
 * @param count Number of stages.
 * @param line Original command text.
 * @param background True for a trailing ampersand.
 * @return Exit status of the last stage, or a shell error code.
 */
int RunPipeline(
    const Command (&stages)[kStages],
    unsigned    count,
    char**      environment,
    const char* line,
    bool        background) noexcept {
    int      pipes[kStages - 1][2];
    unsigned created = 0;
    int      error   = 0;
    while (created + 1 < count) {
        if (pipe2(pipes[created], O_CLOEXEC) != 0) {
            error = errno;
            break;
        }
        ++created;
    }

    if (error == 0 && (background || HasJobs())) {
        return RunJob(stages, count, pipes, line, background);
    }

    pid_t    children[kStages];
    unsigned started = 0;
    if (error == 0) {
        for (; started < count; ++started) {
            const int input  = started > 0 ? pipes[started - 1][0] : -1;
            const int output = started + 1 < count ? pipes[started][1] : -1;
            error = SpawnStage(stages[started], input, output, environment, children[started]);
            if (error != 0) {
                Report(stages[started].args_[0], error);
                break;
            }
        }
    } else {
        Report("pipe", error);
    }

    ClosePipes(pipes, created);
    int result = 0;
    if (error != 0) {
        result = error == ENOENT || error == ENOTDIR ? 127 : 126;
    }
    for (unsigned index = 0; index < started; ++index) {
        int   status;
        pid_t child;
        do {
            child = waitpid(children[index], &status, 0);
        } while (child < 0 && errno == EINTR);
        if (child != children[index]) {
            result = 1;
        } else if (index + 1 == count) {
            result = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        }
    }
    return result;
}

/**
 * @brief Finds the process home directory for an operand-free cd.
 * @param environment Terminated inherited environment vector.
 * @return Borrowed HOME value or null.
 */
const char* HomeDirectory(char* const* environment) noexcept {
    constexpr char prefix[] = "HOME=";
    for (; environment != nullptr && *environment != nullptr; ++environment) {
        unsigned length = 0;
        while (length < sizeof(prefix) - 1 && (*environment)[length] == prefix[length]) {
            ++length;
        }
        if (length == sizeof(prefix) - 1) {
            return *environment + length;
        }
    }
    return nullptr;
}

/**
 * @brief Changes pathname expansion using short or named shell options.
 * @param args Option words following set or sh.
 * @param count Number of words available.
 * @param expand Updated only for a recognized option.
 * @return Number of consumed words or zero for an unsupported form.
 */
unsigned ExpansionOption(char* const* args, unsigned count, bool& expand) noexcept {
    if (!count || (args[0][0] != '-' && args[0][0] != '+')) {
        return 0;
    }
    const char* name = args[0] + 1;
    if (MatchesText(name, "f")) {
        expand = args[0][0] == '+';
        return 1;
    }
    if (MatchesText(name, "o") && count >= 2 && MatchesText(args[1], "noglob")) {
        expand = args[0][0] == '+';
        return 2;
    }
    return 0;
}

/**
 * @brief Evaluates one parsed command line including cd, exit and exec builtins.
 * @param line Borrowed source text.
 * @param environment Inherited environment.
 * @param finished Set when exit terminates the interactive loop.
 * @param previous Exit status of the previous pipeline, initially zero.
 * @param expand Pathname expansion mode retained between input lines.
 * @return Command exit status.
 */
int RunLine(
    const char* line,
    char**      environment,
    bool&       finished,
    int         previous,
    bool&       expand) noexcept {
    char      storage[kLine * 2];
    Command   commands[kStages]{};
    Lexer     lexer(line, storage, previous, expand);
    bool      background = false;
    const int count      = Parse(lexer, commands, background);
    if (count <= 0) {
        if (count < 0) {
            Report("invalid command or pipeline");
        }
        return count == 0 ? previous : 2;
    }

    Command& first = commands[0];
    if (!background && count == 1 && first.input_ == nullptr && first.output_ == nullptr) {
        if (MatchesText(first.args_[0], "set")) {
            bool     next = expand;
            unsigned i    = 1;
            while (i < first.count_) {
                const auto consumed = ExpansionOption(first.args_ + i, first.count_ - i, next);
                if (!consumed) {
                    break;
                }
                i += consumed;
            }
            if (i == 1 || i != first.count_) {
                Report("usage: set [-f | +f | -o noglob | +o noglob]");
                return 2;
            }
            expand = next;
            return 0;
        }
        if (MatchesText(first.args_[0], "cd")) {
            if (first.count_ > 2) {
                Report("usage: cd [DIRECTORY]");
                return 2;
            }

            const char* path = first.count_ == 2 ? first.args_[1] : HomeDirectory(environment);
            if (path == nullptr) {
                Report("cd: HOME is unset");
                return 1;
            }
            if (chdir(path) != 0) {
                Report(path, errno);
                return 1;
            }

            return 0;
        }
        if (MatchesText(first.args_[0], "exit")) {
            finished             = true;
            const unsigned index = first.count_ > 1 && MatchesText(first.args_[1], "--") ? 2 : 1;
            if (first.count_ == index) {
                return previous;
            }

            const char* operand = first.args_[index];
            if (first.count_ == index + 1 && isdigit(static_cast<unsigned char>(*operand))) {
                char*      end  = nullptr;
                const auto code = strtoul(operand, &end, 10);
                if (*end == '\0' && code <= 255) {
                    return static_cast<int>(code);
                }
            }
            Report("usage: exit [0-255]");
            return 2;
        }

        const bool foreground = MatchesText(first.args_[0], "fg");
        if (foreground || MatchesText(first.args_[0], "bg")) {
            if (!HasJobs() || first.count_ > 2) {
                Report(foreground ? "usage: fg [%JOB]" : "usage: bg [%JOB]");
                return 2;
            }

            return ResumeJob(first.count_ == 2 ? first.args_[1] : nullptr, foreground);
        }
        if (MatchesText(first.args_[0], "wait")) {
            if (first.count_ > 2) {
                Report("usage: wait [%JOB]");
                return 2;
            }

            return WaitJobs(first.count_ == 2 ? first.args_[1] : nullptr);
        }
        if (MatchesText(first.args_[0], "jobs") && first.count_ == 1) {
            PrintJobs();
            return 0;
        }
        if (MatchesText(first.args_[0], "exec") && first.count_ > 1) {
            PrepareJobExec();
            static_cast<void>(execvp(first.args_[1], first.args_ + 1));
            const int error = errno;
            RestoreJobShell();
            Report(first.args_[1], error);
            return error == ENOENT || error == ENOTDIR ? 127 : 126;
        }
    }
    return RunPipeline(commands, count, environment, line, background);
}

/**
 * @brief Reads one line with echo and backspace from the controlling terminal.
 * @param line Writable line buffer.
 * @param previousCr Persists CRLF handling across calls.
 * @param mask Original mask for the atomic terminal wait, or null without job control.
 * @return One for a complete line, zero for EOF, -1 for overflow or -2 on SIGINT.
 */
int ReadLine(char (&line)[kLine], bool& previousCr, const sigset_t* mask) noexcept {
    size_t   used     = 0;
    bool     overflow = false;
    unsigned escape   = 0;
    for (;;) {
        if (mask) {
            pollfd input{STDIN_FILENO, POLLIN, 0};
            if (ppoll(&input, 1, nullptr, mask) < 0) {
                return errno == EINTR ? -2 : 0;
            }
        }
        char          byte;
        const ssize_t size = read(STDIN_FILENO, &byte, 1);
        if (size < 0 && errno == EINTR) {
            return -2;
        }
        if (size != 1 || byte == '\x04') {
            line[used] = '\0';
            return overflow ? -1 : (used == 0 ? 0 : 1);
        }

        const bool skipLf = previousCr && byte == '\n';
        previousCr        = byte == '\r';
        if (skipLf) {
            continue;
        }
        if (byte == '\n' || byte == '\r') {
            static_cast<void>(Print(STDOUT_FILENO, "\n"));
            line[used] = '\0';
            return overflow ? -1 : 1;
        }
        if (byte == '\x1b') {
            escape = 1;
            continue;
        }
        if (escape == 1 && byte == '[') {
            escape = 2;
            continue;
        }
        if (escape == 2 && byte >= ' ') {
            if (byte >= '@' && byte <= '~') {
                escape = 0;
            }
            continue;
        }
        escape = 0;
        if (overflow) {
            continue;
        }
        if (byte == '\b' || byte == '\x7f') {
            if (used != 0) {
                --used;
                static_cast<void>(Print(STDOUT_FILENO, "\b \b"));
            }
        } else if (byte == '\t' || static_cast<unsigned char>(byte) >= ' ') {
            if (used == sizeof(line) - 1) {
                overflow = true;
            } else {
                line[used++] = byte;
                static_cast<void>(WriteAll(STDOUT_FILENO, &byte, 1));
            }
        }
    }
}

/**
 * @brief Reads a script without consuming the standard input of its commands.
 * @param path Path to the script.
 * @param environment Inherited environment.
 * @param expand Initial pathname expansion mode.
 * @return Last command status or the explicit exit operand.
 */
int RunScript(const char* path, char** environment, bool expand) noexcept {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        Report(path, errno);
        return 126;
    }
    char   line[kLine];
    char   block[256];
    size_t used     = 0;
    int    status   = 0;
    bool   finished = false;
    while (!finished) {
        const ssize_t bytes = read(fd, block, sizeof(block));
        if (bytes < 0) {
            if (errno == EINTR) {
                continue;
            }
            status = 126;
            break;
        }
        for (ssize_t i = 0; i < bytes || (!bytes && used); ++i) {
            const char value = bytes ? block[i] : '\n';
            if (value == '\n') {
                line[used]        = '\0';
                const char* start = line;
                while (*start == ' ' || *start == '\t') {
                    ++start;
                }
                if (*start && *start != '#') {
                    status = RunLine(start, environment, finished, status, expand);
                }
                used = 0;
                if (finished) {
                    break;
                }
            } else if (!value || used == sizeof(line) - 1) {
                status   = 126;
                finished = true;
                break;
            } else if (value != '\r') {
                line[used++] = value;
            }
        }
        if (!bytes) {
            break;
        }
    }
    static_cast<void>(close(fd));
    return status;
}
}  // namespace

/**
 * @brief Runs an interactive shell or evaluates one command with sh -c.
 * @param argc Argument count.
 * @param argv Argument strings.
 * @param envp Inherited environment.
 * @return Shell exit status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    bool finished = false;
    bool expand   = true;
    int  index    = 1;
    while (index < argc) {
        const auto consumed = ExpansionOption(argv + index, argc - index, expand);
        if (!consumed) {
            break;
        }
        index += consumed;
    }
    const bool desktopSession = argc == 2 && MatchesText(argv[1], "--desktop-session");
    if (index < argc && !desktopSession) {
        const char* option   = argv[index];
        const bool  combined = MatchesText(option, "-fc") || MatchesText(option, "-cf");
        if (MatchesText(option, "-c") || combined) {
            if (index + 1 < argc) {
                expand = expand && !combined;
                return RunLine(argv[index + 1], envp, finished, 0, expand);
            }
        } else if (MatchesText(option, "--")) {
            if (index + 1 < argc) {
                return RunScript(argv[index + 1], envp, expand);
            }
        } else if (*option != '-') {
            return RunScript(option, envp, expand);
        }
        Report("usage: sh [-f] [-c COMMAND | [--] FILE]");
        return 2;
    }
    if (desktopSession && (setsid() < 0 || ioctl(STDIN_FILENO, TIOCSCTTY, 0) != 0)) {
        Report("cannot start terminal session", errno);
        return 1;
    }
    if (!InitializeJobs() && desktopSession) {
        Report("cannot start job control", errno);
        return 1;
    }
    char line[kLine];
    bool previousCr = false;
    int  result     = 0;
    while (!finished) {
        /*
         * Keep SIGINT pending across prompt and echo writes. ppoll atomically
         * restores the caller mask while waiting for the next input byte.
         */
        sigset_t   blocked{};
        sigset_t   saved{};
        const bool interactive = HasJobs() && sigaddset(&blocked, SIGINT) == 0 &&
                                 sigprocmask(SIG_BLOCK, &blocked, &saved) == 0;
        const int  status      = Print(STDOUT_FILENO, "sh$ ")
                                     ? ReadLine(line, previousCr, interactive ? &saved : nullptr)
                                     : 0;
        if (interactive) {
            static_cast<void>(sigprocmask(SIG_SETMASK, &saved, nullptr));
        }
        if (status == 0) {
            break;
        }
        if (status == -2) {
            static_cast<void>(Print(STDOUT_FILENO, "\n"));
            previousCr = false;
            result     = 130;
        } else if (status < 0) {
            Report("line too long");
        } else {
            result = RunLine(line, envp, finished, result, expand);
        }
    }
    FinishJobs();
    return result;
}

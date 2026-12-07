/**
 * @file sh.cc
 * @brief Small userspace shell for static programs, pipelines and file redirection.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/spawn.h"
#include "user/include/sys/wait.h"
#include "user/program-io.h"

namespace {

using XOS::MiniOS::Detail::CopyText;
using XOS::MiniOS::Detail::MatchesText;
using XOS::MiniOS::User::Print;
using XOS::MiniOS::User::WriteAll;

constexpr unsigned kStages = 4;
constexpr unsigned kWords  = 12;
constexpr size_t   kLine   = 256;

/**
 * @brief One parsed program invocation and its optional file redirections.
 */
struct Command {
    /**
     * @brief Terminated argument vector borrowing lexer storage.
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
     */
    Lexer(const char* input, char (&storage)[kLine * 2]) noexcept
        : input_(input), output_(storage), end_(storage + sizeof(storage)) {
    }

    /**
     * @brief Finds the next non-blank byte without consuming it.
     * @return Operator, word start, or NUL at end.
     */
    char Next() noexcept {
        while (*input_ == ' ' || *input_ == '\t') {
            ++input_;
        }
        return *input_;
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
     * @return Borrowed decoded token or null on a missing word or syntax error.
     */
    char* Word() noexcept {
        const char next = Next();
        if (next == '\0' || next == '|' || next == '<' || next == '>') {
            return nullptr;
        }

        char* word  = output_;
        char  quote = '\0';
        while (*input_ != '\0') {
            char byte = *input_;
            if (quote == '\0' &&
                (byte == ' ' || byte == '\t' || byte == '|' || byte == '<' || byte == '>')) {
                break;
            }
            ++input_;
            if ((byte == '\'' || byte == '"') && (quote == '\0' || quote == byte)) {
                quote = quote == '\0' ? byte : '\0';
                continue;
            }
            if (byte == '\\' && quote != '\'') {
                if (*input_ == '\0') {
                    return nullptr;
                }
                byte = *input_++;
            }
            if (output_ == end_) {
                return nullptr;
            }
            *output_++ = byte;
        }
        if (quote != '\0' || output_ == end_) {
            return nullptr;
        }
        *output_++ = '\0';
        return word;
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
};

/**
 * @brief Parses a bounded pipeline with optional per-stage redirections.
 * @param lexer Command line reader.
 * @param stages Writable command records.
 * @return Number of stages, zero for blank input, or -1 for malformed input.
 */
int Parse(Lexer& lexer, Command (&stages)[kStages]) noexcept {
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
        } else {
            if (command.count_ == kWords) {
                return -1;
            }
            char* word = lexer.Word();
            if (word == nullptr) {
                return -1;
            }
            command.args_[command.count_++] = word;
        }
    }
    return stages[stage].count_ == 0 ? -1 : static_cast<int>(stage + 1);
}

/**
 * @brief Resolves a bare command name through the built-in /bin path.
 * @param name Borrowed shell command name.
 * @param output Writable executable path.
 * @return False if the complete path would exceed the buffer.
 */
bool Path(const char* name, char (&output)[128]) noexcept {
    size_t length    = 0;
    bool   qualified = false;
    while (name[length] != '\0') {
        qualified |= name[length++] == '/';
    }
    constexpr char prefix[]     = "/bin/";
    const size_t   prefixLength = qualified ? 0 : sizeof(prefix) - 1;
    if (prefixLength + length >= sizeof(output)) {
        return false;
    }
    if (!qualified) {
        CopyText(output, prefix);
    }
    CopyText(output + prefixLength, name);
    return true;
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
    char path[128];
    if (!Path(program.args_[0], path)) {
        return ENAMETOOLONG;
    }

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
        status = posix_spawn(&pid, path, &actions, nullptr, program.args_, environment);
    }
    static_cast<void>(posix_spawn_file_actions_destroy(&actions));
    return status;
}

/**
 * @brief Spawns all pipeline stages before waiting, dropping unused descriptors on error.
 * @param stages Parsed commands in pipeline order.
 * @param count Number of stages.
 * @param environment Inherited shell environment.
 * @return Exit status of the last stage, or a shell error code.
 */
int RunPipeline(const Command (&stages)[kStages], unsigned count, char** environment) noexcept {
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

    for (unsigned index = 0; index < created; ++index) {
        static_cast<void>(close(pipes[index][0]));
        static_cast<void>(close(pipes[index][1]));
    }
    int result = error == 0 ? 0 : 127;
    for (unsigned index = 0; index < started; ++index) {
        int status;
        if (waitpid(children[index], &status, 0) != children[index]) {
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
 * @brief Evaluates one parsed command line including cd, exit and exec builtins.
 * @param line Borrowed source text.
 * @param environment Inherited environment.
 * @param finished Set when exit terminates the interactive loop.
 * @return Command exit status.
 */
int RunLine(const char* line, char** environment, bool& finished) noexcept {
    char      storage[kLine * 2];
    Command   commands[kStages]{};
    Lexer     lexer(line, storage);
    const int count = Parse(lexer, commands);
    if (count <= 0) {
        if (count < 0) {
            Report("invalid command or pipeline");
        }
        return count == 0 ? 0 : 2;
    }

    Command& first = commands[0];
    if (count == 1 && first.input_ == nullptr && first.output_ == nullptr) {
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
        if (MatchesText(first.args_[0], "exit") && first.count_ == 1) {
            finished = true;
            return 0;
        }
        if (MatchesText(first.args_[0], "exec") && first.count_ > 1) {
            char path[128];
            if (!Path(first.args_[1], path)) {
                Report("executable path is too long");
                return 127;
            }
            static_cast<void>(execve(path, first.args_ + 1, environment));
            Report(first.args_[1], errno);
            return 127;
        }
    }
    return RunPipeline(commands, count, environment);
}

/**
 * @brief Reads one line with echo and backspace on the raw serial descriptor.
 * @param line Writable line buffer.
 * @param previousCr Persists CRLF handling across calls.
 * @return One for a complete line, zero for EOF, or -1 for a line that was too long.
 */
int ReadLine(char (&line)[kLine], bool& previousCr) noexcept {
    size_t used     = 0;
    bool   overflow = false;
    for (;;) {
        char byte;
        if (read(STDIN_FILENO, &byte, 1) != 1 || byte == '\x04') {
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
    if (argc == 3 && MatchesText(argv[1], "-c")) {
        return RunLine(argv[2], envp, finished);
    }
    if (argc > 1) {
        Report("usage: sh [-c COMMAND]");
        return 2;
    }

    char line[kLine];
    bool previousCr = false;
    int  result     = 0;
    while (!finished && Print(STDOUT_FILENO, "sh$ ")) {
        const int status = ReadLine(line, previousCr);
        if (status == 0) {
            break;
        }
        if (status < 0) {
            Report("line too long");
        } else {
            result = RunLine(line, envp, finished);
        }
    }
    return result;
}

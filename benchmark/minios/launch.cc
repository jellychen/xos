/**
 * @file launch.cc
 * @brief Native C++20 launch, environment and execution timing checks.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/spawn.h"
#include "user/include/stdlib.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/program-io.h"

namespace {

using XOS::MiniOS::Detail::MatchesText;
using namespace XOS::MiniOS::User;

void Check(bool ok, unsigned line = __builtin_LINE()) noexcept {
    if (!ok) {
        static_cast<void>(Print(2, "launch failure "));
        static_cast<void>(PrintCount(2, line));
        static_cast<void>(Print(2, "\n"));
        _exit(1);
    }
}

void Collect(pid_t pid) noexcept {
    int status = -1;
    Check(pid > 0 && waitpid(pid, &status, 0) == pid && status == 0);
}

uint64_t Now() noexcept {
    timespec time{};
    Check(!clock_gettime(CLOCK_MONOTONIC, &time));
    return time.tv_sec * 1000000000ull + time.tv_nsec;
}

void Report(uint64_t start) noexcept {
    const auto elapsed = Now() - start;
    Check(elapsed && elapsed <= UINT32_MAX && PrintCount(1, elapsed) && Print(1, "\n"));
}

void Create(const char* path, unsigned mode, const char* content) noexcept {
    const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, mode);
    Check(fd >= 0 && Print(fd, content) && !close(fd));
}
}  // namespace

int UserMain(int argc, char** argv, char** envp) noexcept {
    Check(environ == envp);
    if (argc == 2) {
        const auto* value = getenv("MARK");
        Check(value && MatchesText(value, argv[1]) && MatchesText(argv[0], "alias"));
        return 0;
    }
    char  alias[]     = "alias";
    char  parent[]    = "parent";
    char  child[]     = "child";
    char  search[]    = "PATH=/missing:/bin/echo:/bin/";
    char  mark[]      = "MARK=parent";
    char  other[]     = "MARK=child";
    char  isolated[]  = "PATH=/missing";
    char* caller[]    = {search, mark, nullptr};
    char* target[]    = {isolated, other, nullptr};
    char* args[]      = {alias, child, nullptr};
    char* inherited[] = {alias, parent, nullptr};
    environ           = caller;
    Check(!getenv("MAR") && !getenv("MARK=") && !getenv("") && getenv("MARK") == mark + 5);
    pid_t pid = -1;
    errno     = EBUSY;
    Check(posix_spawnp(&pid, "external-data", nullptr, nullptr, args, target) == EACCES);
    Check(pid == -1 && errno == EBUSY);
    Check(execvp("", args) == -1 && errno == ENOENT);
    Check(execvp("./launch", args) == -1 && errno == ENOENT);
    Check(execvp("nosuch", args) == -1 && errno == ENOENT);
    Check(
        execl(
            "bad",
            "a",
            "b",
            "c",
            "d",
            "e",
            "f",
            "g",
            "h",
            "i",
            "j",
            "k",
            "l",
            "m",
            static_cast<const char*>(nullptr)) == -1 &&
        errno == E2BIG);
    for (unsigned i = 0; i < 5; ++i) {
        const auto start = Now();
        Check(!posix_spawnp(&pid, "launch", nullptr, nullptr, args, target));
        Collect(pid);
        Report(start);
    }
    for (unsigned i = 0; i < 5; ++i) {
        const auto start = Now();
        pid              = fork();
        if (!pid) {
            execvp("launch", inherited);
            _exit(2);
        }
        Collect(pid);
        Report(start);
    }
    for (unsigned i = 0; i < 4; ++i) {
        pid = fork();
        if (!pid) {
            constexpr const char* end = nullptr;
            switch (i) {
            case 0: execv("/bin/launch", inherited); break;
            case 1: execl("/bin/launch", "alias", "parent", end); break;
            case 2: execlp("launch", "alias", "parent", end); break;
            case 3: execle("/bin/launch", "alias", "child", end, target); break;
            }
            _exit(3);
        }
        Collect(pid);
    }

    /*
     * A second attempt would fail with EEXIST instead of the original ENOENT.
     */
    char repeated[] = "PATH=/bin:/bin";
    caller[0]       = repeated;
    posix_spawn_file_actions_t actions;
    Check(!posix_spawn_file_actions_init(&actions));
    Check(
        !posix_spawn_file_actions_addopen(&actions, 1, "/once", O_WRONLY | O_CREAT | O_EXCL, 0600));
    Check(!posix_spawn_file_actions_addopen(&actions, 0, "/no-input", O_RDONLY, 0));
    pid = -1;
    Check(posix_spawnp(&pid, "launch", &actions, nullptr, args, target) == ENOENT);
    Check(pid == -1 && !unlink("/once") && !posix_spawn_file_actions_destroy(&actions));
    caller[0] = nullptr;
    Check(!posix_spawnp(&pid, "launch", nullptr, nullptr, args, target));
    Collect(pid);
    char local[] = "PATH=/missing:";
    caller[0]    = local;
    Check(posix_spawnp(&pid, "launch", nullptr, nullptr, args, target) == ENOENT);
    Check(!posix_spawnp(&pid, "/bin/launch", nullptr, nullptr, args, target));
    Collect(pid);
    Create("/run-text", 0755, "# comment\n/bin/echo success > /proof");
    Check(posix_spawnp(&pid, "run-text", nullptr, nullptr, args, target) == ENOEXEC);
    pid = fork();
    if (!pid) {
        execvp("run-text", inherited);
        _exit(4);
    }
    Collect(pid);
    const int fd = open("/proof", O_RDONLY);
    char      proof[10]{};
    Check(fd >= 0 && read(fd, proof, sizeof(proof)) == 8 && MatchesText(proof, "success\n"));
    Check(!close(fd) && !unlink("/proof") && !unlink("/run-text"));
    environ = envp;
    Check(Print(1, "launch OK\n"));
    return 0;
}

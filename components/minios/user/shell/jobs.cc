/**
 * @file jobs.cc
 * @brief POSIX process group and terminal management for the interactive shell.
 */

#include "user/shell/jobs.h"

#include "user/include/errno.h"
#include "user/include/signal.h"
#include "user/include/sys/wait.h"
#include "user/program-io.h"

namespace XOS::MiniOS::User::Shell {

namespace {

/*
 * Local table is intentionally bounded by the shell's small process budget.
 */
constexpr unsigned kJobs      = 6;
constexpr int      kSignals[] = {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU};
constinit Job      g_jobs[kJobs]{};
constinit unsigned g_order = 0;
constinit pid_t    g_shell = 0;
constinit termios  g_inherited_mode{};
constinit termios  g_shell_mode{};
constinit termios  g_command_mode{};

/**
 * @brief Aggregate lifecycle state of a pipeline.
 */
enum class State {
    /**
     * @brief At least one live member is runnable or waiting for I/O.
     */
    RUNNING,

    /**
     * @brief Every live member has stopped.
     */
    STOPPED,

    /**
     * @brief Every member has exited and been reaped.
     */
    DONE,
};

/**
 * @brief Interrupts the shell's current line read without exiting the shell.
 * @param number Signal delivered by the terminal, always SIGINT.
 */
void CancelLine(int number) noexcept {
    static_cast<void>(number);
}

/**
 * @brief Installs the shell's signal dispositions.
 */
void CatchJobSignals() noexcept {
    struct sigaction action{};
    action.sa_handler = CancelLine;
    static_cast<void>(sigaction(SIGINT, &action, nullptr));
    for (int number : kSignals) {
        if (number != SIGINT) {
            static_cast<void>(signal(number, SIG_IGN));
        }
    }
}

/**
 * @brief Returns a stable one-based identifier for a table slot.
 * @param job Job held in the shell's table.
 * @return Identifier accepted by fg and bg.
 */
unsigned Number(const Job& job) noexcept {
    return static_cast<unsigned>(&job - g_jobs) + 1;
}

/**
 * @brief Derives a pipeline state from all unreaped stages.
 * @param job Pipeline to inspect.
 * @return Combined state of the job.
 */
State Inspect(const Job& job) noexcept {
    bool live = false;
    for (unsigned index = 0; index < job.count_; ++index) {
        if (job.children_[index] != 0) {
            live = true;
            if (!WIFSTOPPED(job.statuses_[index])) {
                return State::RUNNING;
            }
        }
    }
    return live ? State::STOPPED : State::DONE;
}

/**
 * @brief Updates the stage that produced a wait status.
 * @param job Job that may own the child.
 * @param pid Child returned by waitpid.
 * @param status Received wait status.
 * @return True when the job contained the child.
 */
bool Record(Job& job, pid_t pid, int status) noexcept {
    for (unsigned index = 0; index < job.count_; ++index) {
        if (job.children_[index] == pid) {
            job.statuses_[index] = status;
            if (WIFEXITED(status) || WIFSIGNALED(status)) {
                job.children_[index] = 0;
            }
            return true;
        }
    }
    return false;
}

/**
 * @brief Collects every currently available child status without blocking the shell.
 */
void Refresh() noexcept {
    for (;;) {
        int         status;
        const pid_t pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED);
        if (pid <= 0) {
            return;
        }
        for (Job& job : g_jobs) {
            if (job.order_ != 0 && Record(job, pid, status)) {
                break;
            }
        }
    }
}

/**
 * @brief Prints the job number without a trailing newline.
 * @param job Job in the main shell table.
 */
void PrintNumber(const Job& job) noexcept {
    static_cast<void>(Print(STDOUT_FILENO, "["));
    static_cast<void>(PrintCount(STDOUT_FILENO, Number(job)));
    static_cast<void>(Print(STDOUT_FILENO, "] "));
}

/**
 * @brief Displays one job state and its command text.
 * @param job Job to display.
 * @param state Label such as Running or Stopped.
 */
void PrintState(const Job& job, const char* state) noexcept {
    PrintNumber(job);
    static_cast<void>(Print(STDOUT_FILENO, state));
    static_cast<void>(Print(STDOUT_FILENO, "  "));
    static_cast<void>(Print(STDOUT_FILENO, job.line_));
    static_cast<void>(Print(STDOUT_FILENO, "\n"));
}

/**
 * @brief Chooses the explicit or most recent unfinished job.
 * @param selector Percent-prefixed table number, or null.
 * @param completed True if a named completed job still has a collectable result.
 * @return Borrowed job slot, or null when it cannot be selected.
 */
Job* Select(const char* selector, bool completed = false) noexcept {
    if (selector != nullptr) {
        if (*selector++ != '%') {
            return nullptr;
        }
        unsigned number = 0;
        for (; *selector != '\0'; ++selector) {
            if (*selector < '0' || *selector > '9') {
                return nullptr;
            }
            number = number * 10 + static_cast<unsigned>(*selector - '0');
            if (number > kJobs) {
                return nullptr;
            }
        }
        if (number == 0) {
            return nullptr;
        }
        Job& job = g_jobs[number - 1];
        return job.order_ != 0 && (completed || Inspect(job) != State::DONE) ? &job : nullptr;
    }
    Job* recent = nullptr;
    for (Job& job : g_jobs) {
        if (job.order_ != 0 && Inspect(job) != State::DONE &&
            (recent == nullptr || job.order_ > recent->order_)) {
            recent = &job;
        }
    }
    return recent;
}

/**
 * @brief Reclaims foreground access and reapplies the shell's line editor settings.
 */
void ReclaimTerminal() noexcept {
    static_cast<void>(tcsetpgrp(STDIN_FILENO, g_shell));
    static_cast<void>(tcsetattr(STDIN_FILENO, TCSANOW, &g_shell_mode));
}

/**
 * @brief Returns the exit status of the final pipeline stage.
 * @param job Finished pipeline.
 * @return Conventional shell status.
 */
int Result(const Job& job) noexcept {
    const int status = job.statuses_[job.count_ - 1];
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

}  // namespace

/**
 * @brief Enables interactive job control on the foreground terminal.
 * @return True when terminal and signal setup succeeded.
 */
bool InitializeJobs() noexcept {
    const pid_t group = getpgrp();
    if (group <= 0 || tcgetpgrp(STDIN_FILENO) != group ||
        tcgetattr(STDIN_FILENO, &g_inherited_mode) != 0) {
        return false;
    }

    g_shell_mode = g_inherited_mode;
    g_shell_mode.c_lflag &= ~(ICANON | ECHO | ECHONL);
    g_shell_mode.c_lflag |= ISIG;
    g_shell_mode.c_cc[VMIN]  = 1;
    g_shell_mode.c_cc[VTIME] = 0;

    g_command_mode = g_inherited_mode;

    /*
     * Preserve the serial byte mode expected by existing interactive programs.
     */
    g_command_mode.c_lflag |= ISIG;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &g_shell_mode) != 0) {
        return false;
    }
    CatchJobSignals();
    g_shell = group;
    return true;
}

/**
 * @brief Reports whether this shell controls its terminal.
 * @return True in job-control mode.
 */
bool HasJobs() noexcept {
    return g_shell != 0;
}

/**
 * @brief Installs command defaults for the signals the shell itself handles.
 */
void ResetJobSignals() noexcept {
    for (int number : kSignals) {
        static_cast<void>(signal(number, SIG_DFL));
    }
}

/**
 * @brief Restores the editor after exec returned an error.
 */
void RestoreJobShell() noexcept {
    if (HasJobs()) {
        CatchJobSignals();
        ReclaimTerminal();
    }
}

/**
 * @brief Leaves the terminal ready for a successful exec replacement.
 */
void PrepareJobExec() noexcept {
    if (HasJobs()) {
        static_cast<void>(tcsetattr(STDIN_FILENO, TCSANOW, &g_command_mode));
        ResetJobSignals();
    }
}

/**
 * @brief Schedules hangup for unfinished jobs before releasing the shell terminal.
 */
void FinishJobs() noexcept {
    if (!HasJobs()) {
        return;
    }
    Refresh();
    for (const Job& job : g_jobs) {
        if (job.order_ != 0 && Inspect(job) != State::DONE) {
            static_cast<void>(kill(-job.group_, SIGHUP));
            static_cast<void>(kill(-job.group_, SIGCONT));
        }
    }
    static_cast<void>(tcsetattr(STDIN_FILENO, TCSANOW, &g_inherited_mode));
}

/**
 * @brief Obtains space for the next interactive command.
 * @param line Original line, borrowed for the duration of this call.
 * @return Reserved job slot, or null when full.
 */
Job* ReserveJob(const char* line) noexcept {
    Refresh();
    Job* slot = nullptr;
    for (Job& job : g_jobs) {
        if (job.order_ == 0) {
            slot = &job;
            break;
        }
        if (Inspect(job) == State::DONE && (slot == nullptr || job.order_ < slot->order_)) {
            slot = &job;
        }
    }
    if (slot != nullptr) {
        *slot        = {};
        slot->order_ = ++g_order;
        for (unsigned index = 0; index + 1 < sizeof(slot->line_) && line[index] != '\0'; ++index) {
            slot->line_[index] = line[index];
        }
    }
    return slot;
}

/**
 * @brief Resets a slot so it can be reused.
 * @param job Job whose children were all collected.
 */
void ReleaseJob(Job& job) noexcept {
    job.order_ = 0;
}

/**
 * @brief Gives a live job the foreground terminal and its selected terminal settings.
 * @param job Job about to execute or resume.
 * @return True on successful handoff.
 */
bool GiveTerminal(Job& job) noexcept {
    const termios& mode = job.terminal_saved_ ? job.terminal_ : g_command_mode;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &mode) != 0 || tcsetpgrp(STDIN_FILENO, job.group_) != 0) {
        const int error = errno;
        ReclaimTerminal();
        errno = error;
        return false;
    }

    return true;
}

namespace {

/**
 * @brief Waits for a pipeline without consuming wait statuses belonging to other jobs.
 * @param job Selected running or stopped job.
 * @param foreground True when the shell must reclaim and restore the terminal.
 * @return Exit or stop status of the pipeline.
 */
int Wait(Job& job, bool foreground) noexcept {
    for (;;) {
        const State state = Inspect(job);
        if (state == State::DONE) {
            if (foreground) {
                ReclaimTerminal();
            }
            const int result = Result(job);
            ReleaseJob(job);
            return result;
        }
        if (state == State::STOPPED) {
            if (foreground) {
                job.terminal_saved_ = tcgetattr(STDIN_FILENO, &job.terminal_) == 0;
                ReclaimTerminal();
                PrintState(job, "Stopped");
            }
            for (unsigned index = 0; index < job.count_; ++index) {
                if (job.children_[index] != 0) {
                    return 128 + WSTOPSIG(job.statuses_[index]);
                }
            }
        }

        int         status;
        const pid_t pid = waitpid(-job.group_, &status, WUNTRACED | WCONTINUED);
        if (pid > 0) {
            static_cast<void>(Record(job, pid, status));
        } else if (errno == EINTR && !foreground) {
            return 128 + SIGINT;
        } else if (errno != EINTR) {
            if (foreground) {
                ReclaimTerminal();
            }
            return 1;
        }
    }
}

}  // namespace

/**
 * @brief Waits for completion or suspension of the job that owns the terminal.
 * @param job Foreground job slot.
 * @return Exit or stop status of the pipeline.
 */
int WaitForeground(Job& job) noexcept {
    return Wait(job, true);
}

/**
 * @brief Writes the number and process group of a newly launched background job.
 * @param job Job just handed off by the shell.
 */
void PrintStarted(const Job& job) noexcept {
    PrintNumber(job);
    static_cast<void>(PrintCount(STDOUT_FILENO, job.group_));
    static_cast<void>(Print(STDOUT_FILENO, "\n"));
}

/**
 * @brief Displays active and recently completed jobs.
 */
void PrintJobs() noexcept {
    Refresh();
    for (Job& job : g_jobs) {
        if (job.order_ == 0) {
            continue;
        }
        switch (Inspect(job)) {
        case State::RUNNING: PrintState(job, "Running"); break;
        case State::STOPPED: PrintState(job, "Stopped"); break;
        case State::DONE:
            PrintState(job, "Done");
            ReleaseJob(job);
            break;
        }
    }
}

/**
 * @brief Sends SIGCONT to the selected job and optionally waits in its foreground.
 * @param selector Explicit %N or null to choose the most recent job.
 * @param foreground Whether to transfer the terminal.
 * @return Shell command result.
 */
int ResumeJob(const char* selector, bool foreground) noexcept {
    Refresh();
    Job* job = Select(selector);
    if (job == nullptr) {
        static_cast<void>(Print(STDERR_FILENO, "sh: no such job\n"));
        return 1;
    }
    if (foreground && !GiveTerminal(*job)) {
        ReportPathError("sh", "terminal", errno);
        return 1;
    }
    if (kill(-job->group_, SIGCONT) != 0) {
        const int error = errno;
        if (foreground) {
            ReclaimTerminal();
        }
        ReportPathError("sh", "continue", error);
        return 1;
    }

    /*
     * Mark live members running immediately. A later wait status confirms their next state.
     */
    for (unsigned index = 0; index < job->count_; ++index) {
        if (job->children_[index] != 0) {
            job->statuses_[index] = 0;
        }
    }
    if (foreground) {
        return WaitForeground(*job);
    }
    PrintState(*job, "Running");
    return 0;
}

/**
 * @brief Waits without changing the controlling terminal's foreground process group.
 * @param selector Explicit job number, or null for every known job.
 * @return Requested pipeline status, or zero for the entire table.
 */
int WaitJobs(const char* selector) noexcept {
    Refresh();
    if (selector != nullptr) {
        Job* job = Select(selector, true);
        if (job == nullptr) {
            static_cast<void>(Print(STDERR_FILENO, "sh: no such job\n"));
            return 127;
        }

        return Wait(*job, false);
    }
    for (Job& job : g_jobs) {
        if (job.order_ != 0 && Wait(job, false) == 128 + SIGINT) {
            return 128 + SIGINT;
        }
    }
    return 0;
}

}  // namespace XOS::MiniOS::User::Shell

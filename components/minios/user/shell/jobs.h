/**
 * @file jobs.h
 * @brief Interactive terminal ownership, job status tracking and group control.
 */

#ifndef MINIOS_USER_SHELL_JOBS_H
#define MINIOS_USER_SHELL_JOBS_H

#include "user/shell/job.h"

namespace XOS::MiniOS::User::Shell {

/**
 * @brief Enables shell job control when standard input owns the terminal.
 * @return True when the shell acquired its editing mode and signal dispositions.
 */
[[nodiscard]] bool InitializeJobs() noexcept;

/**
 * @brief Reports whether this shell manages foreground terminal ownership.
 * @return True after successful interactive initialization.
 */
[[nodiscard]] bool HasJobs() noexcept;

/**
 * @brief Sets the default dispositions that external commands inherit.
 */
void ResetJobSignals() noexcept;

/**
 * @brief Restores the shell's editing mode and signal dispositions after a failed exec.
 */
void RestoreJobShell() noexcept;

/**
 * @brief Applies normal foreground terminal modes before replacing the whole shell.
 */
void PrepareJobExec() noexcept;

/**
 * @brief Notifies unfinished jobs of shell exit and restores inherited terminal settings.
 */
void FinishJobs() noexcept;

/**
 * @brief Reserves a job slot after updating background child statuses.
 * @param line Borrowed bounded command text.
 * @return Writable reserved job, or null when all slots are active.
 */
[[nodiscard]] Job* ReserveJob(const char* line) noexcept;

/**
 * @brief Clears a reserved job after its children have been collected.
 * @param job Owned shell job slot.
 */
void ReleaseJob(Job& job) noexcept;

/**
 * @brief Transfers terminal ownership and restores the selected job's termios.
 * @param job Job with a live process group.
 * @return True when the group owns the terminal.
 */
[[nodiscard]] bool GiveTerminal(Job& job) noexcept;

/**
 * @brief Waits for all pipeline members to finish or suspend and reclaims the terminal.
 * @param job Foreground job slot.
 * @return Exit status, or 128 plus the stop signal.
 */
[[nodiscard]] int WaitForeground(Job& job) noexcept;

/**
 * @brief Prints the job identifier assigned to a newly started background job.
 * @param job Running background job.
 */
void PrintStarted(const Job& job) noexcept;

/**
 * @brief Prints job states after nonblocking collection of child status changes.
 */
void PrintJobs() noexcept;

/**
 * @brief Resumes one job and optionally makes it foreground.
 * @param selector Optional job number formatted as %N, or null for the most recent.
 * @param foreground True for fg or false for bg.
 * @return Exit status on foreground completion or a shell error code.
 */
[[nodiscard]] int ResumeJob(const char* selector, bool foreground) noexcept;

/**
 * @brief Waits without moving background work to the terminal.
 * @param selector Job number in %N form, or null to wait for the job table.
 * @return Exit status for a selected job, or zero when waiting for all jobs.
 */
[[nodiscard]] int WaitJobs(const char* selector) noexcept;

}  // namespace XOS::MiniOS::User::Shell

#endif

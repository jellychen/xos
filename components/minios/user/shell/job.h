/**
 * @file job.h
 * @brief State of a process group launched by the interactive shell.
 */

#ifndef MINIOS_USER_SHELL_JOB_H
#define MINIOS_USER_SHELL_JOB_H

#include "user/include/termios.h"

namespace XOS::MiniOS::User::Shell {

/*
 * The parser can start at most four processes in a single pipeline.
 */
constexpr unsigned kStages = 4;

/**
 * @brief Process statuses and retained terminal modes for one shell job.
 */
struct Job {
    /**
     * @brief Process group ID once at least one stage has started.
     */
    pid_t group_;

    /**
     * @brief Direct children in pipeline order, zero after an exit was reaped.
     */
    pid_t children_[kStages];

    /**
     * @brief Most recent wait status in each pipeline position.
     */
    int statuses_[kStages];

    /**
     * @brief Number of successfully forked stages.
     */
    unsigned count_;

    /**
     * @brief Launch order used to select the most recent job.
     */
    unsigned order_;

    /**
     * @brief Bounded command text for job reports.
     */
    char line_[256];

    /**
     * @brief Terminal settings captured when this job last stopped.
     */
    termios terminal_;

    /**
     * @brief True once terminal_ contains settings for this job.
     */
    bool terminal_saved_;
};

}  // namespace XOS::MiniOS::User::Shell

#endif

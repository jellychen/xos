/**
 * @file pipe-call.h
 * @brief Parameters for blocked pipe operations in the runtime test.
 */

#ifndef MINIOS_BENCHMARK_PIPE_CALL_H
#define MINIOS_BENCHMARK_PIPE_CALL_H

#include "user/include/sys/types.h"

/**
 * @brief Pipe operation selected for the blocked worker.
 */
enum PipeOperation {
    PIPE_READ,
    PIPE_WRITE,
    PIPE_POLL_WRITE,
};

/**
 * @brief Expected result and payload for a single pipe worker.
 */
struct PipeCall {
    /**
     * @brief Pipe endpoint under test.
     */
    int descriptor;

    /**
     * @brief Blocking operation selected by the test.
     */
    enum PipeOperation operation;

    /**
     * @brief Expected syscall result after wakeup.
     */
    ssize_t expected;

    /**
     * @brief Expected error when the operation fails.
     */
    int error;

    /**
     * @brief Payload byte for transfer verification.
     */
    char byte;
};

#endif  // MINIOS_BENCHMARK_PIPE_CALL_H

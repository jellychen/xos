/**
 * @file process-pipe.h
 * @brief Declares native subprocess stream operations and endpoint ownership.
 */

#ifndef COMMON_PROCESS_PROCESS_PIPE_H
#define COMMON_PROCESS_PROCESS_PIPE_H

#include "launch-settings.h"
#include "../time/deadline.h"
#include "../types/result.h"

#include <span>
#include <utility>

namespace XOS::Common::Detail {

/**
 * @brief Native endpoint pair returned in parent, child order.
 */
using ProcessPipePair = Result<std::array<ProcessHandle, 2>, std::error_code>;

/**
 * @brief Result of a nonblocking transfer on a parent endpoint.
 */
using ProcessTransfer = Result<std::size_t, std::error_code>;

/**
 * @brief Create a pipe with a nonblocking parent endpoint and a blocking child endpoint.
 * @param parentReads True for a captured output stream, false for child input.
 * @return Owned native endpoints or the open or configuration error.
 */
[[nodiscard]] ProcessPipePair OpenProcessPipe(bool parentReads);

/**
 * @brief Open the platform null stream, with handle inheritance initially disabled.
 * @param forReading True for a null input stream.
 * @return Owned handle or a native error.
 */
[[nodiscard]] Result<ProcessHandle, std::error_code> OpenProcessNull(bool forReading);

/**
 * @brief Duplicate a borrowed native stream without consuming the source.
 * @param handle Source handle, valid through this call.
 * @return Owned non-inheritable duplicate or a native error.
 */
[[nodiscard]] Result<ProcessHandle, std::error_code> DuplicateProcessStream(ProcessHandle handle);

/**
 * @brief Close an owned native endpoint.
 * @param handle Valid endpoint or the inheritance sentinel.
 */
void CloseProcessStream(ProcessHandle handle) noexcept;

/**
 * @brief Read ready bytes or report that the pipe would block.
 * @param handle Parent reading endpoint.
 * @param output Borrowed destination.
 * @return Bytes read, zero at EOF, or a native error.
 */
[[nodiscard]] ProcessTransfer ReadProcessStream(
    ProcessHandle   handle,
    std::span<char> output) noexcept;

/**
 * @brief Write available bytes or report that the pipe would block.
 * @param handle Parent writing endpoint.
 * @param input Borrowed bytes.
 * @return Bytes accepted or a native error.
 */
[[nodiscard]] ProcessTransfer WriteProcessStream(
    ProcessHandle    handle,
    std::string_view input) noexcept;

/**
 * @brief Suspend a communication loop while no pipe transfer can make progress.
 * @param endpoints Open endpoints in stdin, stdout and stderr order.
 * @param deadline Optional limit for the wait.
 * @return Empty status or a native wait error.
 */
[[nodiscard]] std::error_code WaitForProcessStreams(
    const std::array<ProcessHandle, 3>& endpoints,
    std::optional<Deadline>             deadline) noexcept;

/**
 * @brief Owns one native endpoint without exposing platform handle APIs.
 */
class ProcessPipe final {
public:

    /**
     * @brief Initialize a closed endpoint.
     */
    ProcessPipe() noexcept = default;

    /**
     * @brief Take ownership of an open endpoint.
     * @param handle Native endpoint.
     */
    explicit ProcessPipe(ProcessHandle handle) noexcept : handle_(handle) {
    }

    /**
     * @brief Move ownership, leaving the source closed.
     * @param other Endpoint to consume.
     */
    ProcessPipe(ProcessPipe&& other) noexcept
        : handle_(std::exchange(other.handle_, kInheritProcessStream)) {
    }

    /**
     * @brief Close this endpoint and take the source endpoint.
     * @param other Endpoint to consume.
     * @return This owner.
     */
    ProcessPipe& operator=(ProcessPipe&& other) noexcept {
        if (this != &other) {
            Close();
            handle_ = std::exchange(other.handle_, kInheritProcessStream);
        }
        return *this;
    }

    /**
     * @brief Close the remaining endpoint.
     */
    ~ProcessPipe() {
        Close();
    }

    /**
     * @brief Access the endpoint for a native launch or transfer.
     * @return Borrowed handle or the closed sentinel.
     */
    [[nodiscard]] ProcessHandle Get() const noexcept {
        return handle_;
    }

    /**
     * @brief Check whether the endpoint is owned and open.
     * @return True while an endpoint is present.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return handle_ != kInheritProcessStream;
    }

    /**
     * @brief Close the endpoint idempotently.
     */
    void Close() noexcept {
        CloseProcessStream(std::exchange(handle_, kInheritProcessStream));
    }

private:

    /**
     * @brief Solely owned endpoint or the closed sentinel.
     */
    ProcessHandle handle_ = kInheritProcessStream;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_PROCESS_PROCESS_PIPE_H

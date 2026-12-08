/**
 * @file pipe.cc
 * @brief Keeps subprocess stream operations linkable on hosts without native pipes.
 */

#include "../../process-pipe.h"

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Indicate that this host cannot open or transfer a subprocess stream.
 * @return Operation-not-supported status.
 */
std::error_code UnsupportedStream() noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace

/**
 * @brief Reject a pipe request without a native stream backend.
 * @param parentReads Requested pipe direction.
 * @return Unsupported-operation error.
 */
ProcessPipePair OpenProcessPipe([[maybe_unused]] bool parentReads) {
    return ProcessPipePair::Failure(UnsupportedStream());
}

/**
 * @brief Reject opening the platform null device.
 * @param forReading Requested direction.
 * @return Unsupported-operation error.
 */
Result<ProcessHandle, std::error_code> OpenProcessNull([[maybe_unused]] bool forReading) {
    return Result<ProcessHandle, std::error_code>::Failure(UnsupportedStream());
}

/**
 * @brief Reject native handle redirection on an unsupported host.
 * @param handle Unused native handle.
 * @return Unsupported-operation error.
 */
Result<ProcessHandle, std::error_code> DuplicateProcessStream(
    [[maybe_unused]] ProcessHandle handle) {
    return Result<ProcessHandle, std::error_code>::Failure(UnsupportedStream());
}

/**
 * @brief Release no resources on the unsupported backend.
 * @param handle Unused endpoint.
 */
void CloseProcessStream([[maybe_unused]] ProcessHandle handle) noexcept {
}

/**
 * @brief Reject a stream read on the unsupported backend.
 * @param handle Unused endpoint.
 * @param output Unchanged destination buffer.
 * @return Unsupported-operation error.
 */
ProcessTransfer ReadProcessStream(
    [[maybe_unused]] ProcessHandle   handle,
    [[maybe_unused]] std::span<char> output) noexcept {
    return ProcessTransfer::Failure(UnsupportedStream());
}

/**
 * @brief Reject a stream write on the unsupported backend.
 * @param handle Unused endpoint.
 * @param input Unused source buffer.
 * @return Unsupported-operation error.
 */
ProcessTransfer WriteProcessStream(
    [[maybe_unused]] ProcessHandle    handle,
    [[maybe_unused]] std::string_view input) noexcept {
    return ProcessTransfer::Failure(UnsupportedStream());
}

/**
 * @brief Report that no native stream wait is available.
 * @param endpoints Unused endpoints.
 * @param deadline Unused limit.
 * @return Unsupported-operation error.
 */
std::error_code WaitForProcessStreams(
    [[maybe_unused]] const std::array<ProcessHandle, 3>& endpoints,
    [[maybe_unused]] std::optional<Deadline>             deadline) noexcept {
    return UnsupportedStream();
}

}  // namespace XOS::Common::Detail

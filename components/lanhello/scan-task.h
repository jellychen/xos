/**
 * @file scan-task.h
 * @brief Owned async discovery task with polling, cancellation and result retrieval.
 */

#ifndef XOS_LANHELLO_SCAN_TASK_H
#define XOS_LANHELLO_SCAN_TASK_H

#include "api-config.h"
#include "scan-result.h"

#include <chrono>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace XOS::LanHello {

/**
 * @brief Move-only async scan handle. Dropping it requests cancellation without waiting for I/O.
 */
class ScanTask final {
public:

    /**
     * @brief Transfer ownership of a scan.
     * @param other Task to move from.
     */
    ScanTask(ScanTask&& other) noexcept;

    /**
     * @brief Replace a scan and request cancellation of the previous one.
     * @param other Task to move from.
     * @return This task.
     */
    ScanTask& operator=(ScanTask&& other) noexcept;

    /**
     * @brief Request cancellation of an owned scan and release the handle.
     */
    ~ScanTask();

    /**
     * @brief Check whether GetResult can collect the result without waiting.
     * @return True when a result or error is ready and has not yet been collected.
     * @details Call IsReady and result retrieval from the same consumer thread.
     */
    [[nodiscard]] bool IsReady() const;

    /**
     * @brief Request early completion. Can be called from another thread while results are being
     * collected.
     * @details Keep the task alive and at the same address while calling Cancel.
     */
    void Cancel() const noexcept;

    /**
     * @brief Take the scan result, including unsupported and other failures as error codes.
     * @return Devices or an error. Returns invalid_argument if the result was already taken.
     */
    [[nodiscard]] ScanResult GetResult();

#if defined(XOS_LANHELLO_LEGACY_API)
    /**
     * @brief Wait for and take ownership of the result. Call at most once per task.
     * @return Devices collected before timeout or cancellation.
     * @throws std::system_error If the scan could not use the network before the deadline.
     * @throws std::future_error If this task was moved from or its result was already taken.
     */
    [[nodiscard]] std::vector<Device> Get();
#endif

private:

    friend class Discovery;
    struct State;

    /**
     * @brief Complete a scan immediately when its discovery object could not start.
     * @param error Capability error returned by GetResult.
     */
    explicit ScanTask(std::error_code error) noexcept;

    /**
     * @brief Launch a scan that excludes the publishing device.
     * @param timeout Scan duration.
     * @param excludeId Local identifier copied into the worker.
     * @details Failures are delivered through GetResult.
     */
    ScanTask(std::chrono::milliseconds timeout, std::string_view excludeId);

    /**
     * @brief Owns the result and cancellation state.
     */
    std::unique_ptr<State> state_;

    /**
     * @brief Result available before any asynchronous state was needed.
     */
    std::optional<std::error_code> immediate_;
};

}  // namespace XOS::LanHello

#endif  // XOS_LANHELLO_SCAN_TASK_H

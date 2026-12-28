/**
 * @file diagnostic-output.h
 * @brief Attach device diagnostic storage only when a kernel emits messages.
 */

#ifndef PARALLIX_CORE_DIAGNOSTIC_OUTPUT_H
#define PARALLIX_CORE_DIAGNOSTIC_OUTPUT_H

#include "driver.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Wrap one device executor with synchronous diagnostic delivery.
 * @param execute Actual device submission callback.
 * @return A callback that keeps all records on device until the batch finishes.
 */
[[nodiscard]] Submit WithDiagnostics(Submit execute);

/**
 * @brief Read only the requested diagnostic allocation and decode its reserved messages.
 * @param log One completed or pending tape batch.
 * @return Complete text in device reservation order.
 * @throws std::runtime_error For failed transfer, invalid records or overflow.
 */
[[nodiscard]] std::string ReadLog(const DiagnosticLog& log);

/**
 * @brief Validate a backend argument list with any internal log slot removed.
 * @param kernel Frozen program.
 * @param dispatch Physical device arguments.
 * @throws std::invalid_argument For missing storage or inconsistent bindings.
 */
void ValidateInvocation(const Kernel& kernel, const Dispatch& dispatch);

}  // namespace XOS::Parallix::Detail

#endif

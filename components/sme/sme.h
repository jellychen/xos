/**
 * @file sme.h
 * @brief Open a named endpoint in one call.
 */

#ifndef XOS_SME_SME_H
#define XOS_SME_SME_H

#include "port.h"
#include "service.h"
#include "wait-set.h"

namespace XOS::Sme {

/**
 * @brief Open a publisher endpoint.
 * @param name Logical service name.
 * @param options Optional service settings.
 * @return Attached port or admission error.
 * @throws std::bad_alloc On allocation failure.
 */
[[nodiscard]] inline Result<Port> Publish(std::string_view name, const Options& options = {}) {
    return Port::Open(name, Role::PUBLISHER, options);
}

/**
 * @brief Open a subscriber endpoint.
 * @param name Logical service name.
 * @param options Optional service settings.
 * @return Attached port or admission error.
 * @throws std::bad_alloc On allocation failure.
 */
[[nodiscard]] inline Result<Port> Subscribe(std::string_view name, const Options& options = {}) {
    return Port::Open(name, Role::SUBSCRIBER, options);
}

/**
 * @brief Open a client endpoint.
 * @param name Logical service name.
 * @param options Optional service settings.
 * @return Attached port or admission error.
 * @throws std::bad_alloc On allocation failure.
 */
[[nodiscard]] inline Result<Port> Connect(std::string_view name, const Options& options = {}) {
    return Port::Open(name, Role::CLIENT, options);
}

/**
 * @brief Open a server endpoint.
 * @param name Logical service name.
 * @param options Optional service settings.
 * @return Attached port or admission error.
 * @throws std::bad_alloc On allocation failure.
 */
[[nodiscard]] inline Result<Port> Serve(std::string_view name, const Options& options = {}) {
    return Port::Open(name, Role::SERVER, options);
}

/**
 * @brief Open a listener endpoint.
 * @param name Logical service name.
 * @param options Optional service settings.
 * @return Attached port or admission error.
 * @throws std::bad_alloc On allocation failure.
 */
[[nodiscard]] inline Result<Port> Listen(std::string_view name, const Options& options = {}) {
    return Port::Open(name, Role::LISTENER, options);
}

/**
 * @brief Open a notifier endpoint.
 * @param name Logical service name.
 * @param options Optional service settings.
 * @return Attached port or admission error.
 * @throws std::bad_alloc On allocation failure.
 */
[[nodiscard]] inline Result<Port> Notifier(std::string_view name, const Options& options = {}) {
    return Port::Open(name, Role::NOTIFIER, options);
}

/**
 * @brief Open a writer endpoint.
 * @param name Logical service name.
 * @param options Optional service settings.
 * @return Attached port or admission error.
 * @throws std::bad_alloc On allocation failure.
 */
[[nodiscard]] inline Result<Port> Writer(std::string_view name, const Options& options = {}) {
    return Port::Open(name, Role::WRITER, options);
}

/**
 * @brief Open a reader endpoint.
 * @param name Logical service name.
 * @param options Optional service settings.
 * @return Attached port or admission error.
 * @throws std::bad_alloc On allocation failure.
 */
[[nodiscard]] inline Result<Port> Reader(std::string_view name, const Options& options = {}) {
    return Port::Open(name, Role::READER, options);
}

}  // namespace XOS::Sme

#endif  // XOS_SME_SME_H

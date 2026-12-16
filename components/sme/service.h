/**
 * @file service.h
 * @brief Discover running services and reuse their advertised pool configuration.
 */

#ifndef XOS_SME_SERVICE_H
#define XOS_SME_SERVICE_H

#include "options.h"

#include <vector>

namespace XOS::Sme {

/**
 * @brief Snapshot a named service without attaching a new participant.
 */
struct Service {
    /**
     * @brief Original logical service name.
     */
    std::string name_;

    /**
     * @brief Messaging pattern associated with this service name.
     */
    Pattern pattern_;

    /**
     * @brief Compatible settings for joining the discovered service in OPEN mode.
     */
    Options options_;
};

/**
 * @brief Inspect live services in one domain without reserving any ports or payload slots.
 * @param domain Logical service namespace.
 * @param directory Optional UTF-8 application directory used when opening the services.
 * @return Snapshot sorted by name and pattern or a native lookup failure.
 * @throws std::bad_alloc If path or snapshot storage cannot be allocated.
 * @details A service can disappear before the caller attempts to open its port.
 */
[[nodiscard]] Result<std::vector<Service>> Discover(
    std::uint32_t      domain    = 0,
    const std::string& directory = {});

}  // namespace XOS::Sme

#endif  // XOS_SME_SERVICE_H

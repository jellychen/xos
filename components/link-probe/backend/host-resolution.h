/**
 * @file backend/host-resolution.h
 * @brief Exchanges one system name lookup result between the resolver and readiness loop.
 */

#ifndef XOS_LINK_PROBE_BACKEND_HOST_RESOLUTION_H
#define XOS_LINK_PROBE_BACKEND_HOST_RESOLUTION_H

#include "../options.h"
#include "../result.h"
#include "address.h"

#include <common/thread/stop-token.h>

#include <atomic>
#include <exception>
#include <memory>
#include <string>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Keeps a hostname lookup alive independently of the waiting diagnostic.
 */
struct HostResolution {
    /**
     * @brief Address, outcome and optional failure published by the resolver.
     */
    Address            address_;
    Result             result_;
    std::exception_ptr failure_;

    /**
     * @brief Elects one publisher and synchronizes reading the completed lookup.
     */
    std::atomic_flag  published_;
    std::atomic<bool> ready_{false};

    /**
     * @brief Removes a lookup from the resolver queue when its diagnostic retires.
     */
    XOS::Common::StopSource stop_;
};

/**
 * @brief Submit an admitted hostname request to the asynchronous name service.
 * @param resolution Shared state owned by the waiting diagnostic and the name service.
 * @param host Owned hostname.
 * @param options Requested address family and service.
 */
void StartHostResolution(
    const std::shared_ptr<HostResolution>& resolution,
    std::string&&                          host,
    const Options&                         options);

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_HOST_RESOLUTION_H

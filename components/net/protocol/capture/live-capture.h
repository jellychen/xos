/**
 * @file live-capture.h
 * @brief Internal platform interface for passive, nonblocking capture.
 */

#ifndef NXR_NET_PROTOCOL_CAPTURE_LIVE_CAPTURE_H
#define NXR_NET_PROTOCOL_CAPTURE_LIVE_CAPTURE_H

#include "packet.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Net::Detail {

/**
 * @brief Owns a native, non-promiscuous capture source with one reader.
 */
class LiveCapture {
public:

    /**
     * @brief Release the backend and close its operating system resources.
     */
    virtual ~LiveCapture() = default;

    /**
     * @brief Read and decode a bounded number of packets without blocking.
     * @return A decoded observation if the batch contained one.
     * @throws Error If the device could not be read.
     */
    [[nodiscard]] virtual std::optional<CapturedPacket> Read() = 0;
};

/**
 * @brief Enumerate native interface names on the current host.
 * @return Names to pass to Open, or an empty list when there are no interfaces.
 * @throws Error If enumeration failed or live capture is unsupported.
 */
[[nodiscard]] std::vector<std::string> ListCaptureInterfaces();

/**
 * @brief Open the selected native device in passive, nonblocking mode.
 * @param name Interface identifier from ListCaptureInterfaces.
 * @return Owned device ready for capture.
 * @throws Error If the interface, permissions or link layer preclude live capture.
 */
[[nodiscard]] std::unique_ptr<LiveCapture> OpenLiveCapture(const std::string& name);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_CAPTURE_LIVE_CAPTURE_H

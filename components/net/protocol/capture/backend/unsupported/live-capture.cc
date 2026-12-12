/**
 * @file live-capture.cc
 * @brief Reports that the platform has no native capture backend available to this app.
 */

#include "protocol/capture/live-capture.h"
#include "core/error.h"

namespace Net::Detail {

/**
 * @brief Distinguish an absent backend from an empty interface list.
 * @throws Error Always reports UNSUPPORTED.
 */
std::vector<std::string> ListCaptureInterfaces() {
    throw Error(ErrorKind::UNSUPPORTED, "Live capture is unavailable on this platform");
}

/**
 * @brief Reject live capture on platforms that lack an available backend.
 * @param name Interface identifier requested by the caller.
 * @throws Error On every call.
 */
std::unique_ptr<LiveCapture> OpenLiveCapture(const std::string& name) {
    throw Error(ErrorKind::UNSUPPORTED, "Live capture is unavailable on this platform: " + name);
}

}  // namespace Net::Detail

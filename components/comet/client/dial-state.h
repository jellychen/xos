/**
 * @file dial-state.h
 * @brief Retains connection-attempt state only on the client.
 */

#ifndef XOS_COMET_CLIENT_DIAL_STATE_H
#define XOS_COMET_CLIENT_DIAL_STATE_H

#include "../backend/uv/loop.h"

#include <chrono>
#include <string>
#include <vector>

namespace XOS::Comet::Detail {

/**
 * @brief Client-only state allocated lazily for each connection attempt.
 */
struct DialState {
    /**
     * @brief Candidate index, retry round and address fallback during asynchronous resolution.
     */
    std::size_t                                    endpoint_ = 0;
    std::uint32_t                                  retry_    = 0;
    std::uint64_t                                  connect_deadline_ = 0;
    std::unique_ptr<std::vector<sockaddr_storage>> alternatives_;
    uv_getaddrinfo_t*                              resolve_ = nullptr;
    /**
     * @brief HELLO state for candidate selection and user diagnostics.
     */
    Loop::TimerId             hello_timer_ = Loop::no_timer_;
    std::uint64_t             hello_sent_  = 0;
    std::uint32_t             hello_token_ = 0;
    std::chrono::microseconds sample_{};
};

/**
 * @brief Retains a native lookup until its asynchronous completion.
 */
class Resolution final {
public:

    /**
     * @brief Request, outgoing generation and stable numeric DNS service.
     */
    uv_getaddrinfo_t request_{};
    std::uint64_t    id_ = 0;
    std::string      service_;
};

}  // namespace XOS::Comet::Detail

#endif

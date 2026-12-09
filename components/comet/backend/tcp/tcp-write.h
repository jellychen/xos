/**
 * @file tcp-write.h
 * @brief Retains write data and queue accounting until native completion.
 */

#ifndef XOS_COMET_BACKEND_TCP_WRITE_H
#define XOS_COMET_BACKEND_TCP_WRITE_H

#include "../stream-transport.h"

namespace XOS::Comet::Detail {

/**
 * @brief Owns an in-flight native TCP write.
 */
struct TcpWrite {
    /**
     * @brief Submitted native request and wire bytes retained through completion.
     */
    uv_write_t request_{};
    Frame      frame_;
    /**
     * @brief Queue budget charged while the write is pending.
     */
    std::size_t charge_ = 0;
};

}  // namespace XOS::Comet::Detail

#endif

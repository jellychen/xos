/**
 * @file client.h
 * @brief Single ordered FSKit request stream shared by concurrent callbacks.
 */

#ifndef STRATA_PLATFORM_MACOS_NATIVE_CLIENT_H
#define STRATA_PLATFORM_MACOS_NATIVE_CLIENT_H

#include "channel.h"

#include <mutex>

namespace XOS::Strata::Platform::Native {

/**
 * @brief Own a local connection. A transport failure permanently ends the stream.
 */
class Client final {
public:

    /**
     * @brief Close the owned socket after callbacks have returned.
     */
    ~Client();

    /**
     * @brief Take ownership of a connected socket and verify its host.
     * @param socket Connected descriptor, consumed even on failure.
     * @return Zero or a positive errno.
     */
    [[nodiscard]] int Attach(int socket);

    /**
     * @brief Perform one ordered operation, including the full payload transfer.
     * @param message Request replaced by the matching reply.
     * @param bytes Borrowed request bytes.
     * @param output Optional direct read destination, null for no reply payload.
     * @param capacity Writable bytes in output.
     * @return Zero or a positive POSIX error. No mutation is ever replayed.
     */
    [[nodiscard]] int Call(
        Message&         message,
        std::string_view bytes    = {},
        void*            output   = nullptr,
        std::size_t      capacity = 0);

private:

    /**
     * @brief Serialize requests and detect a broken connection permanently.
     */
    std::mutex mutex_;
    int        socket_ = -1;
};

}

#endif

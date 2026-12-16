/**
 * @file client.cc
 * @brief Stream bytes directly to FSKit buffers and fail closed on disconnect.
 */

#include "client.h"

#include <cerrno>
#include <unistd.h>
#include <utility>

namespace XOS::Strata::Platform::Native {

/**
 * @brief Release the single owned socket after the final callback.
 */
Client::~Client() {
    if (socket_ >= 0) {
        close(socket_);
    }
}

/**
 * @brief Set up one local connection before publishing the volume.
 * @param socket Connected descriptor transferred by the extension.
 * @return Zero or a positive errno.
 */
int Client::Attach(int socket) {
    std::lock_guard lock(mutex_);
    const int       error = socket_ >= 0 ? EBUSY : Configure(socket);
    if (error) {
        close(socket);
        return error;
    }
    socket_ = socket;
    return 0;
}

/**
 * @brief Validate the reply operation and byte count before touching the output.
 * @param message In-out header.
 * @param bytes Borrowed request data.
 * @param output Optional reply buffer.
 * @param capacity Writable size, zero if absent.
 * @return Zero or the host's positive errno, EIO for a broken stream.
 */
int Client::Call(Message& message, std::string_view bytes, void* output, std::size_t capacity) {
    std::lock_guard lock(mutex_);
    if (socket_ < 0) {
        return EIO;
    }
    if (bytes.size() > Message::limit_ || (capacity && !output)) {
        return EINVAL;
    }
    const auto op = message.op_;
    if (Send(socket_, message, bytes) || Header(socket_, message) || message.op_ != op ||
        message.error_ < 0 || (message.error_ && message.length_) || message.length_ > capacity ||
        Receive(socket_, output, message.length_)) {
        close(std::exchange(socket_, -1));
        return EIO;
    }
    return message.error_;
}

}

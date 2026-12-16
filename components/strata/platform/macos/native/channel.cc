/**
 * @file channel.cc
 * @brief Frame local requests without exposing a network listener.
 */

#include "channel.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

namespace XOS::Strata::Platform::Native {

/**
 * @brief Admit only the mounting user's local peer and suppress SIGPIPE.
 * @param fd Connected local socket.
 * @return Zero or a positive errno.
 */
int Configure(int fd) noexcept {
    uid_t uid = 0;
    gid_t gid = 0;
    if (getpeereid(fd, &uid, &gid) < 0) {
        return errno;
    }
    if (uid != geteuid()) {
        return EACCES;
    }

    /*
     * These timeouts apply to incomplete frames, never to an idle mount.
     */
    const int     yes = 1;
    const timeval timeout{30, 0};
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes)) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) < 0) {
        return errno;
    }
    return 0;
}

/**
 * @brief Send a complete frame without replaying a partial mutation.
 * @param fd Connected socket.
 * @param message Fixed request or reply.
 * @param bytes Borrowed trailing data.
 * @return Zero or a positive errno.
 */
int Send(int fd, const Message& message, std::string_view bytes) noexcept {
    if (bytes.size() > Message::limit_) {
        return E2BIG;
    }
    Message header = message;
    header.length_ = static_cast<std::uint32_t>(bytes.size());
    iovec parts[]  = {
        {                        &header, sizeof(header)},
        {const_cast<char*>(bytes.data()),   bytes.size()}
    };
    const int count = bytes.empty() ? 1 : 2;
    for (int i = 0; i < count;) {
        const auto sent = writev(fd, parts + i, count - i);
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent <= 0) {
            return sent < 0 ? errno : EPIPE;
        }
        auto consumed = static_cast<std::size_t>(sent);
        while (i < count && consumed >= parts[i].iov_len) {
            consumed -= parts[i++].iov_len;
        }
        if (consumed) {
            parts[i].iov_base = static_cast<char*>(parts[i].iov_base) + consumed;
            parts[i].iov_len -= consumed;
        }
    }
    return 0;
}

/**
 * @brief Reject corrupt lengths and unknown protocol revisions.
 * @param fd Connected socket.
 * @param message Receives the header.
 * @return Zero or a positive errno.
 */
int Header(int fd, Message& message) noexcept {
    if (const int error = Receive(fd, &message, sizeof(message))) {
        return error;
    }
    return message.magic_ == Message::signature_ && message.length_ <= Message::limit_ ? 0 : EPROTO;
}

/**
 * @brief Read a complete payload or reject the connection.
 * @param fd Connected local socket.
 * @param data Borrowed destination.
 * @param size Remaining bytes.
 * @return Zero or a positive errno.
 */
int Receive(int fd, void* data, std::size_t size) noexcept {
    auto* cursor = static_cast<char*>(data);
    while (size) {
        const auto received = read(fd, cursor, size);
        if (received < 0 && errno == EINTR) {
            continue;
        }
        if (received <= 0) {
            return received < 0 ? errno : ECONNRESET;
        }
        cursor += received;
        size -= static_cast<std::size_t>(received);
    }
    return 0;
}

}

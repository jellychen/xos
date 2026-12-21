/**
 * @file message.h
 * @brief Scatter/gather socket message layout.
 */

#ifndef MINIOS_USER_SYS_MESSAGE_H
#define MINIOS_USER_SYS_MESSAGE_H

#include "user/include/sys/cmsg.h"
#include "user/include/sys/uio.h"

/**
 * @brief Caller-owned name, payload vectors and optional control buffer.
 */
struct msghdr {
    /**
     * @brief Optional peer address and byte capacity.
     */
    void* msg_name;

    /**
     * @brief Address capacity or returned address length in bytes.
     */
    socklen_t msg_namelen;

    /**
     * @brief Payload vectors and their count.
     */
    struct iovec* msg_iov;

    /**
     * @brief Number of payload vectors supplied.
     */
    int msg_iovlen;

    /**
     * @brief Ancillary data, capacity on entry and actual length on return.
     */
    void* msg_control;

    /**
     * @brief Ancillary capacity or returned control length in bytes.
     */
    socklen_t msg_controllen;

#if __SIZEOF_POINTER__ == 8
    /**
     * @brief Retain the upper word reserved by the 64-bit compatibility ABI.
     */
    unsigned : 32;
#endif

    /**
     * @brief Receive status including payload or control truncation.
     */
    int msg_flags;
};

/**
 * @brief Advances to the next complete header without overflowing the buffer.
 * @param message Message containing the control records.
 * @param current Current header inside the buffer.
 * @return Next header or null at the end.
 */
static inline struct cmsghdr* MiniOSNextHeader(
    const struct msghdr*  message,
    const struct cmsghdr* current) {
    if (!current) {
        return CMSG_FIRSTHDR(message);
    }
    const size_t offset = (size_t)current - (size_t)message->msg_control;
    if (offset > message->msg_controllen) {
        return NULL;
    }

    const size_t left = message->msg_controllen - offset;
    if (left < CMSG_LEN(0) || current->cmsg_len < CMSG_LEN(0) ||
        current->cmsg_len > left - CMSG_LEN(0) ||
        CMSG_ALIGN(current->cmsg_len) > left - CMSG_LEN(0)) {
        return NULL;
    }

    return (struct cmsghdr*)((unsigned char*)current + CMSG_ALIGN(current->cmsg_len));
}

#define CMSG_NXTHDR(message, current) MiniOSNextHeader((message), (current))

#endif

/**
 * @file cmsg.h
 * @brief Native ancillary data layout and checked message iteration.
 */

#ifndef MINIOS_USER_SYS_CMSG_H
#define MINIOS_USER_SYS_CMSG_H

#include "user/include/sys/types.h"

#define SCM_RIGHTS 1
#define MSG_CTRUNC 8
#define MSG_CMSG_CLOFORK 0x20000000
#define MSG_CMSG_CLOEXEC 0x40000000

/**
 * @brief Control header followed by a variable length payload.
 */
struct cmsghdr {
    /**
     * @brief Total unpadded length, protocol level and control type.
     */
    socklen_t cmsg_len;

#if __SIZEOF_POINTER__ == 8
    /**
     * @brief Retain the upper word reserved by the 64-bit compatibility ABI.
     */
    unsigned : 32;
#endif

    /**
     * @brief Protocol level defining the ancillary payload.
     */
    int cmsg_level;

    /**
     * @brief Message kind within that protocol level.
     */
    int cmsg_type;
};

#define CMSG_ALIGN(n) (((n) + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1))
#define CMSG_LEN(n) (CMSG_ALIGN(sizeof(struct cmsghdr)) + (n))
#define CMSG_SPACE(n) CMSG_LEN(CMSG_ALIGN(n))
#define CMSG_DATA(c) ((unsigned char*)(c) + CMSG_LEN(0))
#define CMSG_FIRSTHDR(m)                                               \
    ((m)->msg_controllen < sizeof(struct cmsghdr) ? (struct cmsghdr*)0 \
                                                  : (struct cmsghdr*)(m)->msg_control)

#endif

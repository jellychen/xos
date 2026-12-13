/**
 * @file file-dma.c
 * @brief Issue bounded file datagrams directly from a committed volume to a local test peer.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/sched.h"
#include "user/include/unistd.h"

#define CHECK(expr)          \
    do {                     \
        if (!(expr))         \
            _exit(__LINE__); \
    } while (0)

_Noreturn void _start(void) {
    const int                sock  = socket(AF_INET, SOCK_DGRAM, 0);
    const struct sockaddr_in local = {.sin_family = AF_INET, .sin_port = htons(7000)};
    CHECK(sock >= 0 && !bind(sock, (const struct sockaddr*)&local, sizeof(local)));
    const int prefix = open("/prefix", O_CREAT | O_RDWR, 0600);
    const int fd     = open("/payload", O_CREAT | O_RDWR, 0600);
    CHECK(prefix >= 0 && fd >= 0 && write(prefix, "prefix!", 7) == 7);
    unsigned char bytes[2048];
    for (unsigned i = 0; i < sizeof(bytes); ++i) {
        bytes[i] = (unsigned char)(i * 29 + (i >> 8));
    }
    CHECK(write(fd, bytes, sizeof(bytes)) == sizeof(bytes));
    CHECK(write(1, "dma ready\n", 10) == 10);
    const unsigned sizes[] = {1, 17, 511, 512, 513, 1024};
    for (unsigned i = 0; i < 24; ++i) {
        struct sockaddr_in address;
        struct sockaddr*   peer = (struct sockaddr*)&address;
        socklen_t          size = sizeof(address);
        unsigned char      token;
        CHECK(recvfrom(sock, &token, 1, 0, peer, &size) == 1 && token == i);
        if (!i) {
            int attempts = 0;
            do {
                CHECK(minios_sendfileto(sock, fd, 0, 1, peer, size) == -1);
                if (errno != EAGAIN) {
                    break;
                }
                sched_yield();
            } while (++attempts < 2000);
            CHECK(errno == EBUSY && !fsync(fd));
            CHECK(minios_sendfileto(sock, fd, 0, 1025, peer, size) == -1 && errno == EMSGSIZE);
            CHECK(
                minios_sendfileto(sock, fd, sizeof(bytes), 1, peer, size) == -1 && errno == EINVAL);
            CHECK(minios_sendfileto(sock, -1, 0, 1, peer, size) == -1 && errno == EBADF);
        }
        const unsigned length = sizes[i % 6];
        const unsigned offset = (i * 137 + 488) % 1024;
        CHECK(minios_sendfileto(sock, fd, offset, length, peer, size) == length);
    }
    CHECK(lseek(fd, 0, SEEK_CUR) == sizeof(bytes));
    CHECK(!close(prefix) && !close(fd) && !close(sock));
    CHECK(write(1, "dma done\n", 9) == 9);
    _exit(0);
}

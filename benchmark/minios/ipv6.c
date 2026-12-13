/**
 * @file ipv6.c
 * @brief Exercise off-machine datagrams and TCP through the native socket ABI.
 */

#include "user/include/netinet/in.h"
#include "user/include/unistd.h"

#define CHECK(test)          \
    do {                     \
        if (!(test))         \
            _exit(__LINE__); \
    } while (0)

_Noreturn void _start(void) {
    int                 udp     = socket(AF_INET6, SOCK_DGRAM, 0);
    int                 tcp     = socket(AF_INET6, SOCK_STREAM, 0);
    struct sockaddr_in6 address = {.sin6_family = AF_INET6, .sin6_port = htons(7070)};
    CHECK(udp >= 0 && tcp >= 0);
    CHECK(!bind(udp, (struct sockaddr*)&address, sizeof(address)));
    CHECK(!bind(tcp, (struct sockaddr*)&address, sizeof(address)));
    CHECK(!listen(tcp, 2));
    CHECK(write(1, "ready6\n", 7) == 7);
    unsigned char bytes[1024];
    for (int i = 0; i < 5; ++i) {
        socklen_t length = sizeof(address);
        CHECK(recvfrom(udp, bytes, sizeof(bytes), 0, (struct sockaddr*)&address, &length) == 513);
        CHECK(length == 28 && address.sin6_family == AF_INET6 && address.sin6_port == htons(8000));
        CHECK(address.sin6_addr.s6_addr[0] == 0xfd && address.sin6_addr.s6_addr[15] == 3);
        for (int j = 0; j < 513; ++j) {
            CHECK(bytes[j] == (unsigned char)(j + i));
        }
        CHECK(sendto(udp, bytes, 513, 0, (struct sockaddr*)&address, length) == 513);
    }
    socklen_t length = sizeof(address);
    int       fd     = accept(tcp, (struct sockaddr*)&address, &length);
    CHECK(
        fd >= 0 && length == 28 && address.sin6_family == AF_INET6 &&
        address.sin6_addr.s6_addr[15] == 3);
    CHECK(read(fd, bytes, sizeof(bytes)) == 5);
    CHECK(write(fd, bytes, 5) == 5);
    CHECK(read(fd, bytes, 1) == 0);
    CHECK(!close(fd) && !close(udp) && !close(tcp));
    _exit(0);
}

/**
 * @file kqueue-unavailable.cc
 * @brief Simulates a runtime without kqueue for the service poll integration test.
 */

#include <cerrno>

#include <sys/event.h>

extern "C" int kqueue() {
    errno = ENOSYS;
    return -1;
}

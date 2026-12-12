/* Shared MiniOS and Linux workload. Each result is the median of five batch means in ns/op. */
#ifdef MINIOS_NATIVE_POSIX
#include "user/include/pthread.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/eventfd.h"
#include "user/include/stdlib.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/uio.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#define _GNU_SOURCE
#include <pthread.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#ifdef MINIOS_COMPARE
#include <sys/reboot.h>
void CheckEvents(void);
#endif
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>
#endif

#include <stdint.h>

enum { kSamples = 5, kIterations = 1000, kWarmup = 50 };
static int requests[2];
static int replies[2];
static int counter;
static int events;

static void EventRoundTrip(void) {
    struct epoll_event output;
    eventfd_t value;
    if (eventfd_write(counter, 1) || epoll_wait(events, &output, 1, 0) != 1 ||
        output.data.fd != counter || eventfd_read(counter, &value) || value != 1) {
        _exit(12);
    }
}

static uint64_t Now(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) {
        _exit(1);
    }
    return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static void SmallBlock(void) {
    unsigned char* bytes = malloc(64);
    if (!bytes) {
        _exit(11);
    }
    bytes[63] = 1;
    __asm__ volatile("" : : "r"(bytes) : "memory");
    free(bytes);
}

static void MapPage(void) {
    volatile unsigned char* page = mmap(
        0, 4096, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (page == MAP_FAILED || page[0] != 0) {
        _exit(2);
    }
    page[0] = 1;
    if (munmap((void*)page, 4096)) {
        _exit(3);
    }
}

static void VectorPipe(void) {
    char input[] = "12345678";
    char output[8];
    const struct iovec source[] = {{input, 4}, {input + 4, 4}};
    const struct iovec dest[] = {{output, 4}, {output + 4, 4}};
    if (writev(requests[1], source, 2) != 8 || readv(requests[0], dest, 2) != 8 ||
        output[0] != '1' || output[7] != '8') {
        _exit(4);
    }
}

static void* Echo(void* context) {
    char byte;
    for (unsigned i = 0; i < kWarmup + kSamples * kIterations; ++i) {
        if (read(requests[0], &byte, 1) != 1 || write(replies[1], &byte, 1) != 1) {
            _exit(5);
        }
    }
    return context;
}

static void RoundTrip(void) {
    char byte;
    if (write(requests[1], "a", 1) != 1 || read(replies[0], &byte, 1) != 1 || byte != 'a') {
        _exit(6);
    }
}

static void Measure(const char* name, void (*operation)(void)) {
    uint64_t samples[kSamples];
    for (unsigned i = 0; i < kWarmup; ++i) {
        operation();
    }
    for (unsigned sample = 0; sample < kSamples; ++sample) {
        const uint64_t start = Now();
        for (unsigned i = 0; i < kIterations; ++i) {
            operation();
        }
        const uint64_t elapsed = Now() - start;
        unsigned index = sample;
        while (index && samples[index - 1] > elapsed) {
            samples[index] = samples[index - 1];
            --index;
        }
        samples[index] = elapsed;
    }

    /* Keep formatting, console traffic and thread creation outside the timed intervals. */
    uint64_t value = samples[kSamples / 2] / kIterations;
    char line[64];
    unsigned length = 0;
    while (*name) {
        line[length++] = *name++;
    }
    line[length++] = ' ';
    unsigned first = length;
    do {
        line[length++] = '0' + value % 10;
        value /= 10;
    } while (value);
    for (unsigned last = length - 1; first < last; ++first, --last) {
        char swap = line[first];
        line[first] = line[last];
        line[last] = swap;
    }
    line[length++] = '\n';
    if (write(1, line, length) != (ssize_t)length) {
        _exit(7);
    }
}

static int Run(void) {
    if (pipe(requests) || pipe(replies)) {
        return 8;
    }
    Measure("malloc-free-64", SmallBlock);
    Measure("map-touch-unmap", MapPage);
    Measure("pipe-writev-readv", VectorPipe);
    events = epoll_create1(0);
    counter = eventfd(0, EFD_NONBLOCK);
    struct epoll_event interest = {.events = EPOLLIN | EPOLLET, .data.fd = counter};
    if (epoll_ctl(events, EPOLL_CTL_ADD, counter, &interest)) {
        return 13;
    }
    Measure("eventfd-epoll", EventRoundTrip);
    close(events);
    close(counter);
    pthread_t worker;
    if (pthread_create(&worker, 0, Echo, 0)) {
        return 9;
    }
    Measure("thread-pipe-roundtrip", RoundTrip);
    return pthread_join(worker, 0) ? 10 : 0;
}

#ifdef MINIOS_NATIVE_POSIX
_Noreturn void _start(void) {
    _exit(Run());
}
#else
int main(void) {
    int status = Run();
#ifdef MINIOS_COMPARE
    if (!status) {
        CheckEvents();
    }
    /* The comparison initramfs has no init system to reap PID 1. */
    if (getpid() == 1) {
        reboot(RB_POWER_OFF);
    }
#endif
    return status;
}
#endif

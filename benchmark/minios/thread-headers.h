/**
 * @file thread-headers.h
 * @brief C17 compile checks for native synchronization limits and signatures.
 */

#ifndef MINIOS_BENCHMARK_THREAD_HEADERS_H
#define MINIOS_BENCHMARK_THREAD_HEADERS_H

#include "user/include/limits.h"

_Static_assert(SEM_VALUE_MAX >= _POSIX_SEM_VALUE_MAX, "semaphore range");
_Static_assert(PTHREAD_KEYS_MAX >= _POSIX_THREAD_KEYS_MAX, "thread keys");
_Static_assert(PTHREAD_DESTRUCTOR_ITERATIONS >= _POSIX_THREAD_DESTRUCTOR_ITERATIONS, "destructors");
_Static_assert(IOV_MAX >= _XOPEN_IOV_MAX, "vector capacity");
_Static_assert(SSIZE_MAX >= _POSIX_SSIZE_MAX, "transfer size");
_Static_assert(CHAR_MIN == ((char)-1 < 0 ? SCHAR_MIN : 0), "plain char signedness");
_Static_assert(CHAR_BIT == 8 && UCHAR_MAX == (unsigned char)-1, "byte range");
_Static_assert(USHRT_MAX == (unsigned short)-1 && UINT_MAX == (unsigned)-1, "integer range");
_Static_assert(
    ULONG_MAX == (unsigned long)-1 && ULLONG_MAX == (unsigned long long)-1,
    "wide integer range");

#include "user/include/arpa/inet.h"
#include "user/include/netdb.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/spawn.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"
#include "user/include/unistd.h"

_Static_assert(sizeof(sem_t) == 8, "native semaphore storage");
_Static_assert((ssize_t)SSIZE_MAX > 0 && (size_t)SSIZE_MAX == (size_t)-1 / 2, "ssize_t range");

#define MINIOS_SIGNATURE(function, type) \
    _Static_assert(_Generic(&(function), type: 1, default: 0), #function)

MINIOS_SIGNATURE(clock_gettime, int (*)(clockid_t, struct timespec*));
MINIOS_SIGNATURE(clock_getres, int (*)(clockid_t, struct timespec*));
MINIOS_SIGNATURE(nanosleep, int (*)(const struct timespec*, struct timespec*));
MINIOS_SIGNATURE(pthread_mutexattr_getpshared, int (*)(const pthread_mutexattr_t*, int*));
MINIOS_SIGNATURE(pthread_mutexattr_setpshared, int (*)(pthread_mutexattr_t*, int));
MINIOS_SIGNATURE(pthread_condattr_getpshared, int (*)(const pthread_condattr_t*, int*));
MINIOS_SIGNATURE(pthread_condattr_setpshared, int (*)(pthread_condattr_t*, int));
MINIOS_SIGNATURE(pthread_getschedparam, int (*)(pthread_t, int*, struct sched_param*));
MINIOS_SIGNATURE(pthread_setschedparam, int (*)(pthread_t, int, const struct sched_param*));
MINIOS_SIGNATURE(sched_getscheduler, int (*)(pid_t));
MINIOS_SIGNATURE(sched_setscheduler, int (*)(pid_t, int, const struct sched_param*));
MINIOS_SIGNATURE(sched_getparam, int (*)(pid_t, struct sched_param*));
MINIOS_SIGNATURE(sched_setparam, int (*)(pid_t, const struct sched_param*));
MINIOS_SIGNATURE(sched_get_priority_min, int (*)(int));
MINIOS_SIGNATURE(sched_get_priority_max, int (*)(int));
MINIOS_SIGNATURE(sched_rr_get_interval, int (*)(pid_t, struct timespec*));
MINIOS_SIGNATURE(sched_getcpu, int (*)(void));
MINIOS_SIGNATURE(pthread_cancel, int (*)(pthread_t));
MINIOS_SIGNATURE(pthread_setcancelstate, int (*)(int, int*));
MINIOS_SIGNATURE(pthread_setcanceltype, int (*)(int, int*));
MINIOS_SIGNATURE(pthread_testcancel, void (*)(void));
MINIOS_SIGNATURE(getenv, char* (*)(const char*));
MINIOS_SIGNATURE(execve, int (*)(const char*, char* const*, char* const*));
MINIOS_SIGNATURE(execv, int (*)(const char*, char* const*));
MINIOS_SIGNATURE(execvp, int (*)(const char*, char* const*));
MINIOS_SIGNATURE(execl, int (*)(const char*, const char*, ...));
MINIOS_SIGNATURE(execlp, int (*)(const char*, const char*, ...));
MINIOS_SIGNATURE(execle, int (*)(const char*, const char*, ...));
MINIOS_SIGNATURE(
    posix_spawn,
    int (*)(
        pid_t*,
        const char*,
        const posix_spawn_file_actions_t*,
        const posix_spawnattr_t*,
        char* const*,
        char* const*));
MINIOS_SIGNATURE(
    posix_spawnp,
    int (*)(
        pid_t*,
        const char*,
        const posix_spawn_file_actions_t*,
        const posix_spawnattr_t*,
        char* const*,
        char* const*));
MINIOS_SIGNATURE(pipe, int (*)(int*));
MINIOS_SIGNATURE(pipe2, int (*)(int*, int));
MINIOS_SIGNATURE(fork, pid_t (*)(void));
MINIOS_SIGNATURE(_Fork, pid_t (*)(void));
MINIOS_SIGNATURE(pthread_atfork, int (*)(void (*)(void), void (*)(void), void (*)(void)));
MINIOS_SIGNATURE(
    clock_nanosleep,
    int (*)(clockid_t, int, const struct timespec*, struct timespec*));
MINIOS_SIGNATURE(sysconf, long (*)(int));
MINIOS_SIGNATURE(sem_init, int (*)(sem_t*, int, unsigned));
MINIOS_SIGNATURE(sem_destroy, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_post, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_wait, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_trywait, int (*)(sem_t*));
MINIOS_SIGNATURE(sem_getvalue, int (*)(sem_t*, int*));
MINIOS_SIGNATURE(sem_timedwait, int (*)(sem_t*, const struct timespec*));
MINIOS_SIGNATURE(sem_clockwait, int (*)(sem_t*, clockid_t, const struct timespec*));
MINIOS_SIGNATURE(pthread_key_create, int (*)(pthread_key_t*, void (*)(void*)));
MINIOS_SIGNATURE(pthread_key_delete, int (*)(pthread_key_t));
MINIOS_SIGNATURE(pthread_getspecific, void* (*)(pthread_key_t));
MINIOS_SIGNATURE(pthread_setspecific, int (*)(pthread_key_t, const void*));

_Static_assert(sizeof(struct in6_addr) == 16, "IPv6 wire size");
_Static_assert(
    _Generic(IN6_IS_ADDR_V4COMPAT(&in6addr_any), int: 1, default: 0),
    "integer predicate");
_Static_assert(_Generic(&in6addr_loopback, const struct in6_addr*: 1, default: 0), "loopback type");
_Static_assert(
    _Generic(((struct ipv6_mreq*)0)->ipv6mr_interface, unsigned: 1, default: 0),
    "interface index");

MINIOS_SIGNATURE(htons, uint16_t (*)(uint16_t));
MINIOS_SIGNATURE(htonl, uint32_t (*)(uint32_t));
MINIOS_SIGNATURE(ntohs, uint16_t (*)(uint16_t));
MINIOS_SIGNATURE(ntohl, uint32_t (*)(uint32_t));
MINIOS_SIGNATURE(inet_addr, in_addr_t (*)(const char*));
MINIOS_SIGNATURE(inet_ntoa, char* (*)(struct in_addr));
MINIOS_SIGNATURE(inet_pton, int (*)(int, const char*, void*));
MINIOS_SIGNATURE(inet_ntop, const char* (*)(int, const void*, char*, socklen_t));
MINIOS_SIGNATURE(getprotoent, struct protoent* (*)(void));
MINIOS_SIGNATURE(getprotobyname, struct protoent* (*)(const char*));
MINIOS_SIGNATURE(getprotobynumber, struct protoent* (*)(int));
MINIOS_SIGNATURE(setprotoent, void (*)(int));
MINIOS_SIGNATURE(endprotoent, void (*)(void));
MINIOS_SIGNATURE(getservent, struct servent* (*)(void));
MINIOS_SIGNATURE(getservbyname, struct servent* (*)(const char*, const char*));
MINIOS_SIGNATURE(getservbyport, struct servent* (*)(int, const char*));
MINIOS_SIGNATURE(setservent, void (*)(int));
MINIOS_SIGNATURE(endservent, void (*)(void));

MINIOS_SIGNATURE(malloc, void* (*)(size_t));
MINIOS_SIGNATURE(calloc, void* (*)(size_t, size_t));
MINIOS_SIGNATURE(realloc, void* (*)(void*, size_t));
MINIOS_SIGNATURE(free, void (*)(void*));
MINIOS_SIGNATURE(aligned_alloc, void* (*)(size_t, size_t));
MINIOS_SIGNATURE(posix_memalign, int (*)(void**, size_t, size_t));
MINIOS_SIGNATURE(strdup, char* (*)(const char*));
MINIOS_SIGNATURE(strndup, char* (*)(const char*, size_t));
MINIOS_SIGNATURE(setenv, int (*)(const char*, const char*, int));
MINIOS_SIGNATURE(putenv, int (*)(char*));
MINIOS_SIGNATURE(unsetenv, int (*)(const char*));
MINIOS_SIGNATURE(clearenv, int (*)(void));
MINIOS_SIGNATURE(ftruncate, int (*)(int, off_t));
MINIOS_SIGNATURE(shm_open, int (*)(const char*, int, mode_t));
MINIOS_SIGNATURE(shm_unlink, int (*)(const char*));
MINIOS_SIGNATURE(mmap, void* (*)(void*, size_t, int, int, int, off_t));
MINIOS_SIGNATURE(mprotect, int (*)(void*, size_t, int));
MINIOS_SIGNATURE(munmap, int (*)(void*, size_t));
MINIOS_SIGNATURE(mlock, int (*)(const void*, size_t));
MINIOS_SIGNATURE(munlock, int (*)(const void*, size_t));
MINIOS_SIGNATURE(msync, int (*)(void*, size_t, int));

MINIOS_SIGNATURE(
    getaddrinfo,
    int (*)(const char*, const char*, const struct addrinfo*, struct addrinfo**));
MINIOS_SIGNATURE(
    getnameinfo,
    int (*)(const struct sockaddr*, socklen_t, char*, socklen_t, char*, socklen_t, int));
MINIOS_SIGNATURE(freeaddrinfo, void (*)(struct addrinfo*));
MINIOS_SIGNATURE(gai_strerror, const char* (*)(int));

#undef MINIOS_SIGNATURE
#endif  // MINIOS_BENCHMARK_THREAD_HEADERS_H

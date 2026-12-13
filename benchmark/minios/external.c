/**
 * @file external.c
 * @brief Independently compiled AArch64 program linked against the MiniOS POSIX archive.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/spawn.h"
#include "user/include/stdlib.h"
#include "user/include/pthread.h"

#include <stdint.h>
#include "user/include/sys/uio.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

static const char kAsset[]   = "/bin/external-data";
static const char kProgram[] = "/bin/external";

static unsigned char* blocks[256];

static void* ReturnBlocks(void* argument) {
    for (unsigned i = (uintptr_t)argument; i < 256; i += 2) {
        if (blocks[i][63] != i) {
            _exit(31);
        }
        free(blocks[i]);
    }
    unsigned char* survivor = malloc(48);
    if (survivor) {
        survivor[47] = 42;
    }
    return survivor;
}

static void CheckHeap(void) {
    /*
     * Cross a slab boundary and publish remote frees from two separate threads.
     */
    for (unsigned i = 0; i < 256; ++i) {
        blocks[i] = malloc(64);
        if (!blocks[i] || (uintptr_t)blocks[i] % 16) {
            _exit(30);
        }
        blocks[i][63] = i;
    }
    pthread_t workers[2];
    for (unsigned i = 0; i < 2; ++i) {
        if (pthread_create(&workers[i], 0, ReturnBlocks, (void*)(uintptr_t)i)) {
            _exit(32);
        }
    }
    for (unsigned i = 0; i < 2; ++i) {
        void* survivor = 0;
        if (pthread_join(workers[i], &survivor) || !survivor ||
            ((unsigned char*)survivor)[47] != 42) {
            _exit(33);
        }
        free(survivor);
    }
    for (size_t n = 1; n <= 1025; ++n) {
        unsigned char* data = calloc(n, 1);
        if (!data || data[0] || data[n - 1]) {
            _exit(34);
        }
        data[n - 1] = 17;
        free(data);
    }
    void* aligned = blocks;
    errno         = EIO;
    if (posix_memalign(&aligned, 24, 1) != EINVAL || aligned != blocks ||
        posix_memalign(&aligned, 64, SIZE_MAX) != ENOMEM || aligned != blocks ||
        posix_memalign(&aligned, 8192, 7) || !aligned || (uintptr_t)aligned % 8192 ||
        errno != EIO) {
        _exit(35);
    }
    free(aligned);
    for (size_t alignment = 8; alignment <= 8192; alignment *= 2) {
        for (size_t bytes = 1; bytes <= 2049; bytes = 2 * bytes + 1) {
            if (posix_memalign(&aligned, alignment, bytes) || !aligned ||
                (uintptr_t)aligned % alignment) {
                _exit(41);
            }
            ((unsigned char*)aligned)[bytes - 1] = 42;
            free(aligned);
        }
    }
    if (aligned_alloc(64, 65) || errno != EINVAL || calloc(SIZE_MAX, 2) || errno != ENOMEM) {
        _exit(36);
    }
    unsigned char* data = aligned_alloc(64, 128);
    if (!data || (uintptr_t)data % 64) {
        _exit(37);
    }
    data[127] = 42;
    data      = realloc(data, 8193);
    if (!data || data[127] != 42 || realloc(data, SIZE_MAX) || errno != ENOMEM || data[127] != 42) {
        _exit(38);
    }
    unsigned char* small = malloc(32);
    if (!small) {
        _exit(39);
    }
    small[0]    = 1;
    pid_t child = fork();
    if (!child) {
        small[0] = 2;
        free(small);
        free(data);
        MiniOSCollectHeap();
        _exit(0);
    }
    int status;
    if (child < 0 || waitpid(child, &status, 0) != child || status || small[0] != 1) {
        _exit(40);
    }
    MiniOSCollectHeap();
    free(small);
    free(data);
    free(0);
}

static int CheckVectorIo(void) {
    static char        fill[4096];
    char               left[]   = "ab";
    char               right[]  = "cde";
    char               first[2] = {0};
    char               last[4]  = {0};
    const struct iovec source[] = {
        { left, 2},
        {    0, 0},
        {right, 3}
    };
    const struct iovec dest[] = {
        {first, 2},
        { last, 4}
    };
    const struct iovec bad[] = {
        {left, 2},
        {   0, 1}
    };
    const struct iovec overflow[] = {
        { left,            1},
        {right, __LONG_MAX__}
    };
    int ends[2];
    if (pipe2(ends, O_NONBLOCK) || fcntl(ends[1], F_SETPIPE_SZ, 4096) != 4096 ||
        write(ends[1], fill, 4093) != 4093 || writev(ends[1], source, 3) != -1 || errno != EAGAIN ||
        read(ends[0], fill, sizeof(fill)) != 4093) {
        return 20;
    }

    /*
     * Leave three bytes before ring wrap. An invalid later range must publish nothing.
     */
    if (writev(ends[0], source + 1, 1) != -1 || errno != EBADF || writev(ends[1], bad, 2) != -1 ||
        errno != EFAULT || readv(ends[0], dest, 2) != -1 || errno != EAGAIN ||
        writev(ends[1], source, 3) != 5 || readv(ends[0], bad, 2) != -1 || errno != EFAULT ||
        readv(ends[0], dest, 2) != 5 || first[1] != 'b' || last[0] != 'c' || last[2] != 'e' ||
        close(ends[1]) || readv(ends[0], dest, 2) != 0 || close(ends[0])) {
        return 21;
    }
    int file = open("/vector", O_CREAT | O_RDWR | O_TRUNC, 0600);
    if (file < 0 || writev(file, overflow, 2) != -1 || errno != EINVAL ||
        readv(file, dest, IOV_MAX + 1) != -1 || errno != EINVAL || writev(file, source, -1) != -1 ||
        errno != EINVAL || writev(file, 0, 1) != -1 || errno != EFAULT ||
        readv(-1, dest, 2) != -1 || errno != EBADF || lseek(file, 0, SEEK_CUR) != 0 ||
        writev(file, source, 3) != 5 || lseek(file, 0, SEEK_SET) || readv(file, dest, 2) != 5 ||
        lseek(file, 0, SEEK_CUR) != 5 || close(file) || unlink("/vector")) {
        return 22;
    }

    /*
     * The first datagram ends exactly at a vector boundary. Never borrow from the next.
     */
    int                udp     = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port   = htons(43127),
        .sin_addr   = {.s_addr = htonl(INADDR_LOOPBACK)}};
    const struct sockaddr* target = (const struct sockaddr*)&address;
    if (udp < 0 || bind(udp, target, sizeof(address)) ||
        sendto(udp, "xy", 2, 0, target, sizeof(address)) != 2 ||
        sendto(udp, "12345", 5, 0, target, sizeof(address)) != 5 || readv(udp, dest, 2) != 2 ||
        first[0] != 'x' || readv(udp, dest, 2) != 5 || first[1] != '2' || last[2] != '5' ||
        readv(udp, dest, 2) != -1 || errno != EAGAIN || close(udp)) {
        return 23;
    }
    return 0;
}

static int CheckMappingReuse(void) {
    char* mapping = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
        return 10;
    }

    /*
     * Pipe transfers exercise both checked kernel copy directions across a page boundary.
     */
    char* split = mapping + 4095;
    int   ends[2];
    split[0] = 'a';
    split[1] = 'b';
    if (pipe(ends) != 0 || write(ends[1], split, 2) != 2) {
        return 11;
    }
    split[0] = split[1] = 0;
    if (read(ends[0], split, 2) != 2 || split[0] != 'a' || split[1] != 'b' || close(ends[0]) != 0 ||
        close(ends[1]) != 0 || munmap(mapping, 8192) != 0) {
        return 12;
    }

    /*
     * Repeat at the same virtual address and reuse the child's process slot and ASID.
     */
    for (char pattern = 1; pattern <= 12; ++pattern) {
        volatile char* renewed =
            mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (renewed != mapping || renewed[0] != 0) {
            return 13;
        }
        renewed[0]  = pattern;
        pid_t child = fork();
        if (child == 0) {
            if (renewed[0] != pattern) {
                _exit(14);
            }
            renewed[0] = 0;
            _exit(renewed[0] != 0 ? 15 : 0);
        }
        int status;
        if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
            WEXITSTATUS(status) != 0 || renewed[0] != pattern || munmap(mapping, 4096) != 0) {
            return 16;
        }
    }
    return 0;
}

static int CheckMapping(void) {
    const int   file = open(kAsset, O_RDONLY);
    struct stat attributes;
    if (file < 0 || fstat(file, &attributes) != 0 || (attributes.st_mode & 0111) != 0 ||
        attributes.st_size != 4108 || lseek(file, 7, SEEK_SET) != 7) {
        return 1;
    }
    if (mmap(0, 4096, PROT_READ, MAP_PRIVATE, file, 1) != MAP_FAILED || errno != EINVAL) {
        return 2;
    }
    char*       first  = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE, file, 0);
    const char* second = mmap(0, 8192, PROT_READ, MAP_PRIVATE, file, 4096);
    if (first == MAP_FAILED || second == MAP_FAILED || lseek(file, 0, SEEK_CUR) != 7 ||
        close(file) != 0 || first[0] != 'f' || first[4096] != 's' || second[0] != 's' ||
        second[11] != '\n' || second[12] != '\0' || second[4095] != '\0') {
        return 3;
    }

    first[0]           = 'X';
    const int reopened = open(kAsset, O_RDONLY);
    char      stored;
    if (reopened < 0 || read(reopened, &stored, 1) != 1 || stored != 'f' || close(reopened) != 0 ||
        munmap(first + 4096, 4096) != 0 || write(STDOUT_FILENO, first + 4096, 1) != -1 ||
        errno != EFAULT || first[0] != 'X' || munmap(first, 4096) != 0 ||
        munmap((void*)second, 8192) != 0) {
        return 4;
    }

    const int writeOnly = open("/mapped-private", O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (writeOnly < 0 || mmap(0, 4096, PROT_READ, MAP_PRIVATE, writeOnly, 0) != MAP_FAILED ||
        errno != EACCES || close(writeOnly) != 0 || unlink("/mapped-private") != 0) {
        return 5;
    }
    return 0;
}

static void TouchPastEnd(void) {
    const int            file    = open(kAsset, O_RDONLY);
    const volatile char* mapping = mmap(0, 8192, PROT_READ, MAP_PRIVATE, file, 4096);
    if (file < 0 || mapping == MAP_FAILED || close(file) != 0 || mapping[0] != 's') {
        _exit(6);
    }
    _exit(mapping[4096]);
}

_Noreturn void _start(int argc, char** argv, char** envp) {
    if (argc == 2 && argv[1][0] == 'f') {
        TouchPastEnd();
    }
    if (argc != 1 || envp[0] == 0 || envp[0][0] != 'P') {
        _exit(7);
    }
    const int vectors = CheckVectorIo();
    if (vectors) {
        _exit(vectors);
    }
    const int status = CheckMapping();
    if (status != 0) {
        _exit(status);
    }
    const int reuse = CheckMappingReuse();
    if (reuse != 0) {
        _exit(reuse);
    }

    CheckHeap();
    char  argument[]  = "fault";
    char  childName[] = "custom-name";
    char* childArgs[] = {childName, argument, 0};
    pid_t child;
    int   childStatus;
    if (posix_spawn(&child, kProgram, 0, 0, childArgs, envp) != 0 ||
        waitpid(child, &childStatus, 0) != child || !WIFSIGNALED(childStatus) ||
        WTERMSIG(childStatus) != 7) {
        _exit(8);
    }
    static const char kComplete[] = "external ELF: private mmap and SIGBUS OK\n";
    _exit(write(STDOUT_FILENO, kComplete, sizeof(kComplete) - 1) == sizeof(kComplete) - 1 ? 0 : 9);
}

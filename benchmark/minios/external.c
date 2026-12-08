/* Independently compiled AArch64 program linked against the MiniOS POSIX archive. */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/spawn.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

static const char kAsset[] = "/bin/external-data";
static const char kProgram[] = "/bin/external";

static int CheckMappingReuse(void) {
    char* mapping = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
        return 10;
    }
    // Pipe transfers exercise both checked kernel copy directions across a page boundary.
    char* split = mapping + 4095;
    int ends[2];
    split[0] = 'a';
    split[1] = 'b';
    if (pipe(ends) != 0 || write(ends[1], split, 2) != 2) {
        return 11;
    }
    split[0] = split[1] = 0;
    if (read(ends[0], split, 2) != 2 || split[0] != 'a' || split[1] != 'b' ||
        close(ends[0]) != 0 || close(ends[1]) != 0 || munmap(mapping, 8192) != 0) {
        return 12;
    }

    // Repeat at the same virtual address and reuse the child's process slot and ASID.
    for (char pattern = 1; pattern <= 12; ++pattern) {
        volatile char* renewed = mmap(
            0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (renewed != mapping || renewed[0] != 0) {
            return 13;
        }
        renewed[0] = pattern;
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
    const int file = open(kAsset, O_RDONLY);
    struct stat attributes;
    if (file < 0 || fstat(file, &attributes) != 0 || (attributes.st_mode & 0111) != 0 ||
        attributes.st_size != 4108 || lseek(file, 7, SEEK_SET) != 7) {
        return 1;
    }
    if (mmap(0, 4096, PROT_READ, MAP_PRIVATE, file, 1) != MAP_FAILED || errno != EINVAL) {
        return 2;
    }
    char* first = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE, file, 0);
    const char* second = mmap(0, 8192, PROT_READ, MAP_PRIVATE, file, 4096);
    if (first == MAP_FAILED || second == MAP_FAILED || lseek(file, 0, SEEK_CUR) != 7 ||
        close(file) != 0 || first[0] != 'f' || first[4096] != 's' || second[0] != 's' ||
        second[11] != '\n' || second[12] != '\0' || second[4095] != '\0') {
        return 3;
    }

    first[0] = 'X';
    const int reopened = open(kAsset, O_RDONLY);
    char stored;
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
    const int file = open(kAsset, O_RDONLY);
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
    const int status = CheckMapping();
    if (status != 0) {
        _exit(status);
    }
    const int reuse = CheckMappingReuse();
    if (reuse != 0) {
        _exit(reuse);
    }

    char argument[] = "fault";
    char childName[] = "custom-name";
    char* childArgs[] = {childName, argument, 0};
    pid_t child;
    int childStatus;
    if (posix_spawn(&child, kProgram, 0, 0, childArgs, envp) != 0 ||
        waitpid(child, &childStatus, 0) != child || !WIFSIGNALED(childStatus) ||
        WTERMSIG(childStatus) != 7) {
        _exit(8);
    }
    static const char kComplete[] = "external ELF: private mmap and SIGBUS OK\n";
    _exit(write(STDOUT_FILENO, kComplete, sizeof(kComplete) - 1) == sizeof(kComplete) - 1 ? 0 : 9);
}

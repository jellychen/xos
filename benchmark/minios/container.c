/**
 * @file container.c
 * @brief Validate simultaneous roots, namespace ID translation, cleanup and abnormal exit.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/signal.h"
#include "user/include/mqueue.h"
#include "user/include/semaphore.h"
#include "user/include/poll.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/un.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

static _Noreturn void failed(unsigned line) {
    char error[] = "container error 000\n";
    error[16] += line / 100;
    error[17] += (line / 10) % 10;
    error[18] += line % 10;
    write(2, error, sizeof(error) - 1);
    _exit(line);
}

#define REQUIRE(x)            \
    do {                      \
        if (!(x))             \
            failed(__LINE__); \
    } while (0)

static void enter(int base, pid_t outer, int notify, int gate, char tag) {
    char          data, path[32];
    struct rlimit old;
    REQUIRE(sem_open("/gate", 0) == SEM_FAILED && errno == ENOENT);
    REQUIRE(sem_open("/gate", O_CREAT | O_EXCL, 0600, 1u) != SEM_FAILED);
    REQUIRE(getpid() == 1 && !getppid() && getpgid(0) == 1 && getsid(0) == 1);
    REQUIRE(kill(outer, 0) == -1 && errno == ESRCH);
    REQUIRE(prlimit(outer, RLIMIT_NOFILE, 0, &old) == -1 && errno == ESRCH);
    REQUIRE(fchdir(base) == -1 && errno == EBADF);
    REQUIRE(open("/host", O_RDONLY) == -1 && errno == ENOENT);
    REQUIRE(!mkdir("/private", 0700) && !chdir("/private"));
    REQUIRE(!symlink("/host", "hidden") && open("hidden", O_RDONLY) == -1 && errno == ENOENT);
    REQUIRE(
        !chdir("/bin/../../..") && getcwd(path, sizeof(path)) == path && path[0] == '/' &&
        !path[1]);
    REQUIRE(open("../host", O_RDONLY) == -1 && errno == ENOENT);
    int file = open("/same", O_CREAT | O_EXCL | O_RDWR, 0600);
    REQUIRE(file >= 0 && write(file, &tag, 1) == 1 && !fsync(file));

    /*
     * Concurrent mount roots may bind the same pathname without sharing a listener.
     */
    const struct sockaddr_un address  = {.sun_family = AF_UNIX, .sun_path = "/inside.sock"};
    const struct sockaddr*   name     = (const struct sockaddr*)&address;
    int                      listener = socket(AF_UNIX, SOCK_STREAM, 0);
    REQUIRE(listener >= 0 && !bind(listener, name, sizeof(address)) && !listen(listener, 2));
    const pid_t inner = fork();
    REQUIRE(inner >= 0);
    if (!inner) {
        REQUIRE(getppid() == 1 && getpid() > 1);
        REQUIRE(pread(file, &data, 1, 0) == 1 && data == tag);
        REQUIRE(!close(listener));
        int client = socket(AF_UNIX, SOCK_STREAM, 0);
        REQUIRE(client >= 0 && !connect(client, name, sizeof(address)));
        REQUIRE(write(client, &tag, 1) == 1 && !close(client));
        _exit(17);
    }
    int peer = accept(listener, 0, 0);
    REQUIRE(peer >= 0 && read(peer, &data, 1) == 1 && data == tag && !close(peer));
    int status;
    REQUIRE(waitpid(inner, &status, 0) == inner && status == (17 << 8));
    REQUIRE(write(notify, &tag, 1) == 1 && read(gate, &data, 1) == 1);
    REQUIRE(pread(file, &data, 1, 0) == 1 && data == tag);
    _exit(0);
}

static void named_ipc(void) {
    sem_t* first = sem_open("/gate", O_CREAT | O_EXCL, 0600, 0u);
    REQUIRE(first != SEM_FAILED && sem_open("/gate", 0) == first);
    REQUIRE(sem_open("/gate", O_CREAT | O_EXCL, 0600, 0u) == SEM_FAILED && errno == EEXIST);
    REQUIRE(!sem_close(first) && sem_trywait(first) == -1 && errno == EAGAIN);
    pid_t child = fork();
    REQUIRE(child >= 0);
    if (!child) {
        REQUIRE(!sem_close(first));
        sem_t* reopened = sem_open("/gate", 0);
        REQUIRE(reopened != SEM_FAILED && !sem_post(reopened) && !sem_close(reopened));
        _exit(0);
    }
    int status;
    REQUIRE(!sem_wait(first) && waitpid(child, &status, 0) == child && !status);
    REQUIRE(!sem_unlink("/gate"));
    sem_t* fresh = sem_open("/gate", O_CREAT | O_EXCL, 0600, 1u);
    REQUIRE(fresh && fresh != first && !sem_wait(fresh) && !sem_close(fresh));
    REQUIRE(!sem_post(first) && !sem_wait(first) && !sem_close(first));

    struct mq_attr attr  = {.mq_maxmsg = 1, .mq_msgsize = 8};
    mqd_t          queue = mq_open("/gate", O_CREAT | O_EXCL | O_RDWR, 0600, &attr);
    REQUIRE(queue >= 0 && !mq_unlink("/gate"));
    struct pollfd item = {queue, POLLIN | POLLOUT, 0};
    REQUIRE(poll(&item, 1, 0) == 1 && item.revents == POLLOUT);
    REQUIRE(!mq_send(queue, "z", 1, 3) && !mq_getattr(queue, &attr) && attr.mq_curmsgs == 1);
    REQUIRE(poll(&item, 1, 0) == 1 && item.revents == POLLIN);
    REQUIRE(mq_receive(queue, (char*)1, 8, 0) == -1 && errno == EFAULT);
    char data[8];
    REQUIRE(mq_receive(queue, data, sizeof(data), 0) == 1 && data[0] == 'z');
    REQUIRE(!mq_close(queue));
}

static void simultaneous(void) {
    int       ready[2], gate[2];
    const int base = open("/", O_RDONLY | O_DIRECTORY);
    REQUIRE(base >= 0 && !pipe(ready) && !pipe(gate));
    pid_t       children[2];
    const pid_t outer = getpid() == 1 ? getppid() : getpid();
    REQUIRE(outer > 1);
    for (int i = 0; i < 2; ++i) {
        children[i] = minios_container_fork();
        REQUIRE(children[i] >= 0);
        if (!children[i]) {
            enter(base, outer, ready[1], gate[0], 'a' + i);
        }
    }
    REQUIRE(!close(ready[1]) && !close(gate[0]));
    char first, second;
    REQUIRE(read(ready[0], &first, 1) == 1 && read(ready[0], &second, 1) == 1 && first != second);
    REQUIRE(open("/same", O_RDONLY) == -1 && errno == ENOENT);
    const struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = "/inside.sock"};
    int                      probe   = socket(AF_UNIX, SOCK_STREAM, 0);
    REQUIRE(probe >= 0 && connect(probe, (const struct sockaddr*)&address, sizeof(address)) == -1);
    REQUIRE(errno == ENOENT && !close(probe));
    REQUIRE(write(gate[1], "ok", 2) == 2);
    for (int i = 0; i < 2; ++i) {
        int status;
        REQUIRE(waitpid(children[i], &status, 0) == children[i] && !status);
    }
    REQUIRE(!close(ready[0]) && !close(gate[1]) && !close(base));
}

static void terminate(void) {
    int ready[2], gate[2];
    REQUIRE(!pipe(ready) && !pipe(gate));
    const pid_t pid = minios_container_fork();
    REQUIRE(pid >= 0);
    char byte;
    if (!pid) {
        int fd = open("/aborted", O_CREAT | O_RDWR, 0600);
        REQUIRE(fd >= 0 && !ftruncate(fd, 8192));
        const pid_t member = fork();
        REQUIRE(member >= 0);
        if (!member) {
            REQUIRE(write(ready[1], "y", 1) == 1);
        }
        read(gate[0], &byte, 1);
        _exit(22);
    }
    REQUIRE(!close(ready[1]) && !close(gate[0]));
    REQUIRE(read(ready[0], &byte, 1) == 1 && byte == 'y');
    REQUIRE(!kill(pid, SIGKILL));
    int status;
    REQUIRE(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    REQUIRE(read(ready[0], &byte, 1) == 0);
    REQUIRE(!close(ready[0]) && !close(gate[1]));
}

_Noreturn void _start(int argc, char** argv) {
    if (getpid() == 1) {
        const pid_t runner = fork();
        REQUIRE(runner >= 0);
        if (runner) {
            int status;
            REQUIRE(waitpid(runner, &status, 0) == runner && !status);
            _exit(0);
        }
    }
    if (argc == 2 && argv[1][0] == 'r') {
        REQUIRE(open("/same", O_RDONLY) == -1 && errno == ENOENT);
        REQUIRE(open("/private", O_RDONLY) == -1 && errno == ENOENT);
        REQUIRE(open("/aborted", O_RDONLY) == -1 && errno == ENOENT);
        struct stat info;
        REQUIRE(stat("/inside.sock", &info) == -1 && errno == ENOENT);
        REQUIRE(open("/host", O_RDONLY) >= 0);
    } else {
        const int fd = open("/host", O_CREAT | O_RDWR, 0600);
        REQUIRE(fd >= 0 && write(fd, "h", 1) == 1);
        named_ipc();
        simultaneous();
        for (int i = 0; i < 40; ++i) {
            terminate();
        }
        simultaneous();
        REQUIRE(!sem_unlink("/gate") && !fsync(fd));
    }
    write(1, "containers OK\n", 14);
    _exit(0);
}

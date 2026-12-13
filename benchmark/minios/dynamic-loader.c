/**
 * @file dynamic-loader.c
 * @brief Exercise an actual AArch64 shared library loaded from the boot image.
 */

#include "user/include/dlfcn.h"
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sys/wait.h"
#include "user/include/sys/mman.h"
#include "user/include/unistd.h"

static void Fail(unsigned line) {
    char message[] = "dl failed 000\n";
    message[10] += line / 100;
    message[11] += line / 10 % 10;
    message[12] += line % 10;
    write(1, message, sizeof(message) - 1);
    _exit(1);
}

#define CHECK(expr)         \
    do {                    \
        if (!(expr))        \
            Fail(__LINE__); \
    } while (0)

static void* tls_worker(void* handle) {
    int* seed            = dlsym(handle, "seed");
    int (*advance)(void) = dlsym(handle, "advance");
    CHECK(seed && *seed == 41 && advance && advance() == 42 && *seed == 42);
    *seed = 73;
    return handle;
}

static void check_dependencies(void) {
    CHECK(!dlopen("/bin/missing.so", RTLD_NOW) && dlerror());
    CHECK(!dlopen("/bin/cycle.so", RTLD_NOW) && dlerror());
    void* handle = dlopen("/bin/import.so", RTLD_NOW);
    CHECK(handle);
    void* owner = dlopen("/bin/provider.so", RTLD_NOW);
    CHECK(owner && owner != handle);
    int* seed = dlsym(handle, "seed");
    CHECK(seed && seed == dlsym(owner, "seed") && *seed == 41);
    CHECK(!dlclose(owner) && dlclose(owner) == -1 && dlerror());
    *seed = 50;
    pthread_t workers[4];
    for (int i = 0; i < 4; ++i) {
        CHECK(!pthread_create(&workers[i], 0, tls_worker, handle));
    }
    for (int i = 0; i < 4; ++i) {
        void* result;
        CHECK(!pthread_join(workers[i], &result) && result == handle);
    }
    int (*advance)(void) = dlsym(handle, "advance");
    CHECK(*seed == 50 && advance && advance() == 51);
    CHECK(!dlclose(handle));
}

static void check_interpreter(void) {
    char* args[] = {"x", "y", 0};
    char* env[]  = {"Z=1", 0};
    CHECK(execve("/bin/bad-pie", args, env) == -1 && errno == ENOEXEC);
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (!pid) {
        execve("/bin/pie", args, env);
        _exit(99);
    }
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
}

_Noreturn void _start(void) {
    CHECK(!dlopen("/bin/echo", RTLD_NOW) && dlerror() && !dlerror());
    CHECK(!dlopen("/bin/no-such-library", RTLD_NOW) && dlerror());
    for (int round = 0; round < 4; ++round) {
        check_dependencies();
        check_interpreter();
        void* handle = dlopen("/bin/arithmetic.so", RTLD_NOW);
        CHECK(handle != 0);
        void* alias = dlopen("/bin/arithmetic.so", RTLD_NOW);
        CHECK(alias == handle && !dlclose(alias));
        CHECK(!dlsym(handle, "local_offset") && dlerror() && !dlerror());
        int (*transform)(int) = (int (*)(int))dlsym(handle, "transform");
        int* bias             = (int*)dlsym(handle, "shared_bias");
        CHECK(transform && bias && *bias == 17);
        CHECK(transform(20) == 42);
        *bias = 27;
        CHECK(transform(20) == 53);
        CHECK(!dlclose(handle));
    }
    void* frame = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(frame != MAP_FAILED);
    CHECK(mprotect(frame, 4096, PROT_READ | PROT_WRITE | PROT_EXEC) == -1 && errno == EINVAL);
    CHECK(!munmap(frame, 4096));
    CHECK(write(1, "shared object OK\n", 17) == 17);
    _exit(0);
}

/* Exercise an actual AArch64 shared library loaded from the boot image. */
#include "user/include/dlfcn.h"
#include "user/include/errno.h"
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

_Noreturn void _start(void) {
    CHECK(!dlopen("/bin/echo", RTLD_NOW) && dlerror() && !dlerror());
    CHECK(!dlopen("/bin/no-such-library", RTLD_NOW) && dlerror());
    for (int round = 0; round < 4; ++round) {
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

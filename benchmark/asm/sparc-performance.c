/**
 * @file sparc-performance.c
 * @brief Freestanding SPARC driver and Clang reference for llvm-performance.cc.
 * @details Compile each entry separately. The harness rejects unresolved relocations.
 * Print seven elapsed times for each side as hexadecimal nanoseconds via Linux write.
 */

#ifndef XOS_ASM_STRESS
#define XOS_ASM_STRESS 1
#endif

typedef unsigned long long Word;
typedef Word               Entry(Word, Word, Word, Word);

#ifdef REFERENCE

/**
 * @brief Computes the independent integer kernel used as the timing reference.
 * @param x First operand or initial accumulator.
 * @param y Second operand.
 * @param mask Bitwise mixing mask.
 * @param n Positive iteration count or subtraction operand.
 * @return Full 64-bit reference result.
 */
Word Kernel(Word x, Word y, Word mask, Word n) {
#ifdef LOOP
    do {
        x = (x + y) ^ mask;
        y = (y - mask) | x;
    } while (--n);
    return x;
#else
    return (((x + y) ^ mask) - n) | (x & n);
#endif
}
#else

/**
 * @brief Issues a three-argument Linux system call on the active SPARC ABI.
 * @param nr System call number.
 * @param a First machine word.
 * @param b Second machine word.
 * @param c Third machine word.
 */
static inline void SystemCall(long nr, long a, long b, long c) {
    /*
     * The Linux trap consumes g1 and the first three outgoing registers.
     */
    register long id __asm__("g1")     = nr;
    register long arg __asm__("o0")    = a;
    register long second __asm__("o1") = b;
    register long third __asm__("o2")  = c;
    __asm__ volatile(
#if __SIZEOF_POINTER__ == 8
        "ta 0x6d"
#else
        "ta 0x10"
#endif
        : "+r"(arg), "+r"(id), "+r"(second), "+r"(third)
        :
        : "memory", "cc");
}

/**
 * @brief Reads the guest monotonic clock with the Linux timespec layout.
 * @return Elapsed nanoseconds, widened before multiplying the seconds field.
 */
static inline Word Timer(void) {
    long ts[2] = {0};
    SystemCall(257, 1, (long)ts, 0);
    return (Word)ts[0] * 1000000000ull + ts[1];
}

/**
 * @brief Checks both code ranges and alternates the order of timed batches.
 * @details The ELF builder enters this function directly. It terminates with Linux exit.
 */
void Start(void) {
    /*
     * The ELF builder fixes the two entry points on separate pages.
     * Volatile addresses preserve the indirect calls in both measurements.
     */
    Entry* volatile f[2];
    f[0]   = (Entry*)0x403000;
    f[1]   = (Entry*)0x404000;
    Word y = 0x76543210ffffffffULL, mask = 0xab34567812345678ULL;
#ifdef LOOP
    Word     fourth = 16;
    unsigned count  = 4096;
#else
    Word     fourth = 0x4321000000000003ULL;
    unsigned count  = 32768;
#endif
    count *= XOS_ASM_STRESS;
    Word     a = 0;
    unsigned n = 1;
    for (unsigned i = 0; i < 128 * XOS_ASM_STRESS; ++i) {
        if (f[0](a, y + i, mask - i, n) != f[1](a, y + i, mask - i, n)) {
            SystemCall(1, 21, 0, 0);
        }
        n = n == 33 ? 1 : n + 1;
        a += mask;
    }

    /*
     * The first pair warms both functions. The first digest must match
     * every later run, regardless of which side was measured first.
     */
    Word expected = 0;
    for (unsigned round = 0; round <= 7; ++round) {
        for (unsigned i = 0; i < 2; ++i) {
            unsigned side   = (round + i) & 1;
            Entry*   fn     = f[side];
            Word     result = 0xaaaaaaaa55555555ULL;
            Word     now    = Timer();
            for (unsigned j = 0; j < count; ++j) {
                result = fn(result, y, mask, fourth);
            }
            Word elapsed = Timer() - now;
            if (round == 0 && i == 0) {
                expected = result;
            }
            if (expected != result || !elapsed) {
                SystemCall(1, 22, 0, 0);
            }
            if (round) {
                /*
                 * Format each 32-bit half separately to avoid library calls
                 * for variable 64-bit shifts in the freestanding V8 driver.
                 */
                char msg[20];
                msg[0] = 'T';
                msg[1] = '0' + side;
                msg[2] = ' ';
                for (unsigned k = 0; k < 16; ++k) {
                    unsigned half = k < 8 ? (unsigned)elapsed : (unsigned)(elapsed >> 32);
                    unsigned x    = (half >> (4 * (k & 7))) & 15;
                    msg[18 - k]   = x < 10 ? '0' + x : 'a' + x - 10;
                }
                msg[19] = '\n';
                SystemCall(4, 1, (long)msg, 20);
            }
        }
    }
    SystemCall(1, 0, 0, 0);
}
#endif

/**
 * @file tls-provider.c
 * @brief Both initialized and zero-filled storage must be instantiated per thread.
 */

_Thread_local int seed = 41;
_Thread_local int calls;

int next_value(void) {
    return ++seed + calls++;
}

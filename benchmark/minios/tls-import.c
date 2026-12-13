/**
 * @file tls-import.c
 * @brief Exercise a TLSDESC relocation bound to a different module.
 */

extern _Thread_local int seed;
extern int               next_value(void);

int advance(void) {
    const int value = seed;
    return next_value() == value + 1 ? seed : -1;
}

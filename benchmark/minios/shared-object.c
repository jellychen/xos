/**
 * @file shared-object.c
 * @brief No libc dependency. Exercise writable data, local and exported addresses, and lazy BSS.
 */

int        shared_bias  = 17;
static int local_offset = 5;
static int calls;
int*       shared_pointer = &local_offset;

int transform(int input) {
    return input + shared_bias + *shared_pointer + calls++;
}

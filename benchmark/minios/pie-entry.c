/**
 * @file pie-entry.c
 * @brief Native position-independent process entry, with no static runtime.
 */

extern int advance(void);

int _start(int argc, char** argv, char** envp) {
    if (argc != 2 || argv[2] || argv[0][0] != 'x' || argv[1][0] != 'y' || !envp || !envp[0] ||
        envp[0][0] != 'Z' || envp[1]) {
        return 11;
    }
    return advance();
}

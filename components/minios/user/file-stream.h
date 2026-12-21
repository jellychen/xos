/**
 * @file file-stream.h
 * @brief Private state shared by byte input, output and descriptor management.
 */

#ifndef MINIOS_USER_FILE_STREAM_H
#define MINIOS_USER_FILE_STREAM_H

#include "user/include/pthread-mutex.h"
#include "user/include/stdio.h"

/**
 * @brief Owns a descriptor and optional buffer until close or replacement.
 * @details Only the registry lock protects linkage and retirement. The recursive
 * stream mutex protects the byte cursor, storage and sticky indicators.
 */
struct MiniOSFile {
    /**
     * @brief Recursive ownership allows explicit locking around standard calls.
     */
    pthread_mutex_t mutex_{0, 0, PTHREAD_MUTEX_RECURSIVE, 0};

    /**
     * @brief Start of borrowed or heap-backed byte storage.
     */
    char* buffer_{};

    /**
     * @brief Bytes available for read-ahead or delayed output.
     */
    size_t capacity_{BUFSIZ};

    /**
     * @brief First unread or unsent byte, including after a partial write.
     */
    size_t first_{};

    /**
     * @brief Exclusive end of bytes held in the active direction.
     */
    size_t end_{};

    /**
     * @brief Owned descriptor, negative after disassociation.
     */
    int fd_;

    /**
     * @brief Requested access and effective append status.
     */
    int flags_;

    /**
     * @brief Buffering policy selected by setvbuf or default initialization.
     */
    int policy_{_IOFBF};

    /**
     * @brief One unsigned byte of pushback, or EOF when unused.
     */
    int pushed_{EOF};

    /**
     * @brief The buffer contains pending writes instead of unread bytes.
     */
    bool writing_{};

    /**
     * @brief A read found no more input since the last successful reset.
     */
    bool eof_{};

    /**
     * @brief Sticky transfer error, cleared explicitly by the caller.
     */
    bool error_{};

    /**
     * @brief Only runtime-allocated buffers are released on close.
     */
    bool owned_{};

    /**
     * @brief Deferred removal while a flush traversal holds the chain.
     */
    bool retired_{};

    /**
     * @brief Older dynamic stream, immutable throughout an active traversal.
     */
    MiniOSFile* next_{};
};

#endif

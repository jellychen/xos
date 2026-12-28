/**
 * @file file-stream.h
 * @brief Private state shared by byte input, output and descriptor management.
 */

#ifndef MINIOS_USER_FILE_STREAM_H
#define MINIOS_USER_FILE_STREAM_H

#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/pthread-mutex.h"
#include "user/include/stdio.h"
#if MINIOS_MODULE_wide_io
#include "user/include/mbstate.h"
#include "user/include/wide-type.h"
#endif

namespace XOS::MiniOS::Detail {

struct MemoryStream;

}  // namespace XOS::MiniOS::Detail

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
     * @brief A rejected scanset character plus one byte available to ungetc.
     */
    unsigned char pushed_[MB_LEN_MAX + 1]{};

    /**
     * @brief Number of pending bytes, read in reverse order before the read window.
     */
    unsigned char push_count_{};

#if MINIOS_MODULE_wide_io
    /**
     * @brief Negative for bytes, positive for wide characters, zero before first I/O.
     */
    signed char orientation_{};

    /**
     * @brief Encoding fixed at the first wide operation, independent of later locale changes.
     */
    bool utf8_{};

    /**
     * @brief Prefix retained across interrupted reads and saved by fgetpos.
     */
    mbstate_t decoder_{};

    /**
     * @brief One pushed wide value outside the byte window, or WEOF when empty.
     */
    wint_t wide_push_{WEOF};
#endif

#if MINIOS_MODULE_memstream
    /**
     * @brief Optional state allocated with a memory stream, null for descriptors.
     */
    XOS::MiniOS::Detail::MemoryStream* memory_{};
#endif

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

    /**
     * @brief Commits byte orientation before a transfer, including an empty format.
     * @return False when the caller has already committed to wide I/O.
     */
    [[nodiscard]] bool BeginBytes() noexcept {
#if MINIOS_MODULE_wide_io
        if (orientation_ > 0) {
            error_ = true;
            errno  = EINVAL;
            return false;
        }
        orientation_ = -1;
#endif
        return true;
    }

#if MINIOS_MODULE_wide_io
    /**
     * @brief Selects a direction without changing established wide orientation.
     * @param output True for writing, false for reading.
     * @return True when the stream is ready.
     */
    [[nodiscard]] bool PrepareWide(bool output) noexcept;

    /**
     * @brief Reads raw input without invoking byte orientation.
     * @return Next unsigned byte or EOF.
     */
    [[nodiscard]] int WideByte() noexcept;

    /**
     * @brief Submits a single encoded character or a native wide memory element.
     * @param data Complete encoded character bytes.
     * @param length Size of this character in bytes.
     * @return True if all bytes were accepted.
     */
    [[nodiscard]] bool WideWrite(const char* data, size_t length) noexcept;
#endif
};

#endif

/**
 * @file file-position.h
 * @brief Logical file offset and restartable stream decoding state.
 */

#ifndef MINIOS_USER_FILE_POSITION_H
#define MINIOS_USER_FILE_POSITION_H

#include "user/include/mbstate.h"
#include "user/include/sys/types.h"

/**
 * @brief Opaque position snapshot with the same layout in every module configuration.
 */
typedef struct {
    /**
     * @brief Byte offset, or element offset for a wide memory stream.
     */
    off_t offset_;

    /**
     * @brief Input prefix saved at the logical offset, initially zero for byte streams.
     */
    mbstate_t decoder_;
} fpos_t;

#endif

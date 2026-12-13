/**
 * @file buffer-range.h
 * @brief Indexed buffer binding and byte interval.
 */

#ifndef XOS_GL_CONTEXT_BUFFER_RANGE_H
#define XOS_GL_CONTEXT_BUFFER_RANGE_H

#include <xos-gl-profile.h>

#if XOS_GL >= 30 || XOS_GLES >= 30
#include <cstdint>

namespace XOS::GL::Detail {

/**
 * @brief A borrowed buffer name and its accessible interval.
 */
struct BufferRange {
    /**
     * @brief Compares all captured members without inspecting padding.
     * @param other Reference value from the same native context.
     * @return True when the members match.
     */
    bool operator==(const BufferRange& other) const noexcept = default;

    /**
     * @brief Zero denotes an unbound index.
     */
    GLint name_{};

    /**
     * @brief Byte offset and length. Zero length selects a whole buffer.
     */
    std::int64_t start_{}, size_{};
};

}
#endif
#endif

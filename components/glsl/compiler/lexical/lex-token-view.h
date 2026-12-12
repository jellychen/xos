/**
 * @file lex-token-view.h
 * @brief Exposes borrowed token/error arrays without container or scanner implementation headers.
 */

#ifndef GLSL_LEX_TOKEN_VIEW_H
#define GLSL_LEX_TOKEN_VIEW_H

#include <cstddef>
#include "lex-token.h"

namespace GLSL {

/**
 * @brief Lightweight immutable view; its owner controls record and source lifetimes.
 */
class LexTokenView final {
public:

    /**
     * @brief Creates a borrowed view without allocating or copying records.
     * @param data Readable records, or null for an empty view.
     * @param size Number of readable records; ignored when data is null.
     */
    constexpr LexTokenView(const LexToken* data = nullptr, std::size_t size = 0) noexcept
        : data_(data), size_(data ? size : 0) {
    }

    /**
     * @brief Returns the original borrowed record pointer.
     * @return Records owned by the wrapper or caller; null for an empty default view.
     */
    constexpr const LexToken* Data() const noexcept {
        return data_;
    }

    /**
     * @brief Returns the number of readable records.
     * @return Array length, not storage capacity.
     */
    constexpr std::size_t Size() const noexcept {
        return size_;
    }

    /**
     * @brief Checks whether the view contains any records.
     * @return True when Size is zero.
     */
    constexpr bool Empty() const noexcept {
        return size_ == 0;
    }

    /**
     * @brief Reads one borrowed record under the ordinary array-indexing precondition.
     * @param index Index strictly smaller than Size.
     * @return Borrowed record; the caller must keep the owning storage alive.
     */
    constexpr const LexToken& operator[](std::size_t index) const noexcept {
        return data_[index];
    }

private:

    /**
     * @brief Borrowed records; their source text is also externally owned.
     */
    const LexToken* data_;

    /**
     * @brief Number of readable records.
     */
    std::size_t size_;
};

/**
 * @brief Supplies the standard range-for protocol without lowercase custom member functions.
 * @param view Borrowed record range.
 * @return Pointer to the first record, possibly null for an empty view.
 */
constexpr const LexToken* begin(LexTokenView view) noexcept {
    return view.Data();
}

/**
 * @brief Supplies the standard range-for end iterator without allocating an iterator object.
 * @param view Borrowed record range.
 * @return One-past-end pointer, or null for a default empty view.
 */
constexpr const LexToken* end(LexTokenView view) noexcept {
    return view.Data() ? view.Data() + view.Size() : nullptr;
}

}

#endif

/**
 * @file field.h
 * @brief Atomic strong edges embedded in managed payloads.
 */

#ifndef COMPONENTS_MEMORA_FIELD_H
#define COMPONENTS_MEMORA_FIELD_H

#include "cell.h"

#include <atomic>
#include <cstddef>
#include <tuple>

/**
 * @brief Declares the exact field list inside a managed type. Pass pointers to all Field members.
 */
#define MEMORA_FIELDS(...)                    \
    static constexpr auto Fields() noexcept { \
        return std::tuple{__VA_ARGS__};       \
    }

namespace XOS::Memora {

template <typename T>
class Local;

/**
 * @brief One or more strong slots. Access through a rooted owner's Load, Store and Clear.
 */
template <typename T, std::size_t Count = 1>
class Field final {
    static_assert(Count != 0);
    template <typename U>
    friend class Local;

    /**
     * @brief Payload type of a child constructed directly into this field.
     */
    using Target = T;

    /**
     * @brief Null-initialized slots with fixed lifetime for concurrent tracing.
     */
    std::atomic<Detail::Cell*> cells_[Count]{};
};

}

#endif

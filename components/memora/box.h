/**
 * @file box.h
 * @brief Typed storage behind the erased collector pointer.
 */

#ifndef COMPONENTS_MEMORA_BOX_H
#define COMPONENTS_MEMORA_BOX_H

#include "cell.h"

#include <type_traits>
#include <utility>

namespace XOS::Memora::Detail {

/**
 * @brief Constructs a nonmoving payload in storage owned by a homogeneous span.
 */
template <typename T>
struct Box final : Cell {
    /**
     * @brief Application value. Reclamation never runs user code.
     */
    T value_;

    /**
     * @brief Builds a value before committing its slot.
     * @param span Exclusive allocation span.
     * @param args Forwarded payload arguments.
     * @throws Propagates payload construction failures.
     */
    template <typename... Args>
    explicit Box(Span* span, Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>)
        : Cell{span}, value_(std::forward<Args>(args)...) {
    }
};

}

#endif

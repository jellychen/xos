/**
 * @file native-scope.cc
 * @brief Pairs native entry and exit during normal return and stack unwinding.
 */

#include "native-scope.h"

#include "thread.h"

namespace XOS::Memora {

/**
 * @brief Freezes the caller's local roots before executing native work.
 * @param thread Current attachment.
 */
NativeScope::NativeScope(Thread& thread) noexcept : thread_(thread) {
    thread_.EnterNative();
}

/**
 * @brief Rejoins the heap before the caller can use local roots again.
 */
NativeScope::~NativeScope() noexcept {
    thread_.LeaveNative();
}

}

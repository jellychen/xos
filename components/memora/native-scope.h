/**
 * @file native-scope.h
 * @brief Scoped native transitions for blocking calls and exception-safe early exits.
 */

#ifndef COMPONENTS_MEMORA_NATIVE_SCOPE_H
#define COMPONENTS_MEMORA_NATIVE_SCOPE_H

namespace XOS::Memora {

class Thread;

/**
 * @brief Freezes the owning attachment until this non-transferable guard leaves scope. Nested
 * guards share a single handshake.
 */
class [[nodiscard]] NativeScope final {
public:

    /**
     * @brief Publishes all managed roots before native code runs.
     * @param thread Current attachment, which must outlive the guard.
     * @details Example: { NativeScope native(gc); worker.join(); }
     */
    explicit NativeScope(Thread& thread) noexcept;

    /**
     * @brief Resumes managed execution on the same thread at the outermost exit.
     */
    ~NativeScope() noexcept;

    /**
     * @brief Keeps each transition paired with a single exit.
     * @param other Guard that owns the transition.
     */
    NativeScope(const NativeScope& other) = delete;

    /**
     * @brief Prevents replacing an active guard.
     * @param other Existing guard.
     * @return Unavailable.
     */
    NativeScope& operator=(const NativeScope& other) = delete;

private:

    /**
     * @brief Borrowed attachment, valid for this lexical scope.
     */
    Thread& thread_;
};

}

#endif

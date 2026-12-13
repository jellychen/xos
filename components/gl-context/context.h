/**
 * @file context.h
 * @brief Reusable snapshot of the current graphics context.
 */

#ifndef XOS_GL_CONTEXT_CONTEXT_H
#define XOS_GL_CONTEXT_CONTEXT_H

#include <memory>
#include <span>

namespace XOS::GL {

/**
 * @brief Original setter type of a generic constant, independent of VAO format.
 */
enum class AttributeType {
    /**
     * @brief Skip this location.
     */
    SKIP,
    /**
     * @brief Floating point value from VertexAttrib.
     */
    FLOAT,
    /**
     * @brief Signed integer from VertexAttribI.
     */
    INT,
    /**
     * @brief Unsigned integer from VertexAttribI.
     */
    UNSIGNED_INT,
    /**
     * @brief Double precision from VertexAttribL on desktop GL 4.1 or newer.
     */
    DOUBLE
};

/**
 * @brief Opaque function address, never called without its typed signature.
 */
using Proc = void (*)();

/**
 * @brief Host lookup for core functions of the current native context.
 */
using Resolver = Proc (*)(const char* name);

/**
 * @brief Owns CPU state only. Keep the native context, GL objects and loader
 * alive and call both operations on the thread where that context is current.
 * @code
 * XOS::GL::Context state(Resolve);
 * if (state.Save()) {
 *     DrawOverlay();
 *     return state.Restore();
 * }
 * @endcode
 */
class Context final {
public:

    /**
     * @brief Creates an empty snapshot for the compiled profile.
     * @param resolve Returns core entry points by name, or null for missing functions.
     * @throws std::bad_alloc If the dispatch table cannot be allocated.
     */
    explicit Context(Resolver resolve);

    /**
     * @brief Releases host storage without changing GL.
     */
    ~Context();

    /**
     * @brief Checks function availability without issuing GL commands.
     * @return True when capture is supported for the supplied profile.
     */
    [[nodiscard]] bool IsSupported() const noexcept;

    /**
     * @brief Replaces the snapshot at an idle rendering boundary.
     * @return False for unsupported capture or a busy context.
     * @throws std::bad_alloc If snapshot storage cannot be allocated.
     */
    [[nodiscard]] bool Save();

    /**
     * @brief Includes explicitly typed current attributes on GL and ES 3.0 or newer.
     * @param types Borrowed only for this call, indexed by attribute location.
     * @pre Use the original setter type and only defined current values.
     * @return False for unsupported types, locations or a busy context.
     * @throws std::bad_alloc If snapshot storage cannot be allocated.
     */
    [[nodiscard]] bool Save(std::span<const AttributeType> types);

    /**
     * @brief Replays a snapshot without consuming it.
     * @return True only if every tracked value matches a fresh driver readback.
     * @throws std::bad_alloc If verification storage cannot be allocated.
     * @details A mismatch can leave partial state. Does not consume driver errors.
     */
    [[nodiscard]] bool Restore() const;

private:

    struct State;

    /**
     * @brief Null for unsupported profiles or incomplete loaders.
     */
    std::unique_ptr<State> state_;
};

}

#endif

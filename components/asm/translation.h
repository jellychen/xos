/**
 * @file translation.h
 * @brief Owns a translated register program and its source diagnostic.
 */

#ifndef XOS_ASM_TRANSLATION_H
#define XOS_ASM_TRANSLATION_H

#include "binding.h"
#include "compiler.h"

#include <memory>

namespace XOS::ASM {
namespace Detail {
class Parser;
}

/**
 * @brief Move-only result returned by Translate. Inspect before compiling or evaluating.
 */
class Translation {
public:

    /**
     * @brief Exposes validated instructions for inspection or execution.
     * @return Borrowed sequence valid until release, empty on failure.
     */
    [[nodiscard]] std::span<const Instruction> Instructions() const& noexcept {
        return data_ && !error_ ? std::span<const Instruction>(data_.get(), size_)
                                : std::span<const Instruction>{};
    }

    /**
     * @brief Blocks views whose storage would expire immediately.
     * @return No temporary views are available.
     */
    std::span<const Instruction> Instructions() const&& = delete;

    /**
     * @brief Publishes an independent copy without retaining the parser or source.
     * @param level Optimization policy for this compilation only.
     * @return Native entry owner or an error.
     */
    [[nodiscard]] Code Compile(Optimization level = Optimization::NONE) const noexcept {
        return CompileFunction(Instructions(), level);
    }

    /**
     * @brief Describes the first translation error.
     * @return Static diagnostic or null on success.
     */
    [[nodiscard]] const char* Error() const noexcept {
        return error_;
    }

    /**
     * @brief Locates the first diagnostic in the original source.
     * @return Zero-based byte offset.
     */
    [[nodiscard]] std::size_t Offset() const noexcept {
        return offset_;
    }

    /**
     * @brief Reports the common type of all return statements.
     * @return Scalar result representation or VOID_VALUE if no return was parsed.
     */
    [[nodiscard]] Type ResultType() const noexcept {
        return result_;
    }

    /**
     * @brief Indicates an entry receiving an argument array and per-call workspace.
     * @return True when the typed caller must supply those addresses.
     */
    [[nodiscard]] bool IsPacked() const noexcept {
        return packed_;
    }

    /**
     * @brief Reports the temporary word count needed by the packed entry.
     * @return Workspace size in words.
     */
    [[nodiscard]] std::size_t Workspace() const noexcept {
        return workspace_;
    }

private:

    friend class Detail::Parser;

    /**
     * @brief Extended calling convention and maximum live temporary storage.
     */
    bool        packed_    = false;
    std::size_t workspace_ = 0;

    /**
     * @brief Instruction storage, initialized length and allocation capacity.
     */
    std::unique_ptr<Instruction[]> data_;
    std::size_t                    size_     = 0;
    std::size_t                    capacity_ = 0;

    /**
     * @brief First error, source offset and common result type.
     */
    const char* error_  = nullptr;
    std::size_t offset_ = 0;
    Type        result_ = Type::VOID_VALUE;
};

/**
 * @brief Translates typed expressions, assignments, conditionals, loops and calls.
 * @param source Trusted program with up to four incoming word arguments named arg0 through arg3.
 * @param bindings Borrowed symbol table. Referenced objects must remain live through execution.
 * @return Independent register program or a diagnostic. No source text is retained.
 */
[[nodiscard]] Translation Translate(
    std::string_view         source,
    std::span<const Binding> bindings = {}) noexcept;

/**
 * @brief Translates typed arguments and inserts conversions at each return.
 * @param source Borrowed complete program.
 * @param bindings External objects and callbacks that remain live through execution.
 * @param parameters Scalar argument types in declaration order.
 * @param result Required return type.
 * @param level Typed forwarding policy. Use the same level when compiling the result.
 * @details Check IsPacked before execution. Packed entries accept a writable input
 * word array in r0 and Workspace() scratch words in r1. Function supplies both.
 * @return Register program or diagnostic.
 */
[[nodiscard]] Translation TranslateTyped(
    std::string_view         source,
    std::span<const Binding> bindings,
    std::span<const Type>    parameters,
    Type                     result,
    Optimization             level = Optimization::NONE) noexcept;

/**
 * @brief Translates source using an inline list of live external objects or functions.
 * @param source Trusted numeric source.
 * @param bindings Symbols to resolve before returning.
 * @return Owned intermediate instructions, or a diagnostic.
 */
[[nodiscard]] inline Translation Translate(
    std::string_view               source,
    std::initializer_list<Binding> bindings) noexcept {
    return Translate(source, std::span<const Binding>(bindings));
}

/**
 * @brief Compiles a trusted source function in a single call.
 * @param source Complete numeric program.
 * @param bindings Live symbols that outlast all native calls.
 * @param level Optimization policy used after successful translation.
 * @return Independent code owner. Use Translate when a detailed source error is needed.
 */
[[nodiscard]] inline Code Compile(
    std::string_view               source,
    std::initializer_list<Binding> bindings = {},
    Optimization                   level    = Optimization::NONE) noexcept {
    return Translate(source, bindings).Compile(level);
}

/**
 * @brief Compiles numeric source without external bindings.
 * @param source Complete trusted numeric program.
 * @param level Requested optimization policy.
 * @return Independent native code owner or a failure status.
 */
[[nodiscard]] inline Code Compile(std::string_view source, Optimization level) noexcept {
    return Compile(source, {}, level);
}

namespace Detail {

/**
 * @brief Translates a fully typed entry with opaque record identity checks.
 * @param source Complete trusted function.
 * @param bindings Objects and callbacks borrowed by generated code.
 * @param parameters Types of all arguments in declaration order.
 * @param result Requested result type.
 * @param records Record identity of each argument, null for scalars.
 * @param output Expected result record, null for a scalar or void.
 * @param level Optimization policy for typed argument forwarding.
 * @return Translation owning the lowered instructions.
 */
[[nodiscard]] Translation TranslateHost(
    std::string_view               source,
    std::span<const Binding>       bindings,
    std::span<const Type>          parameters,
    Type                           result,
    std::span<const Record* const> records,
    const Record*                  output,
    Optimization                   level) noexcept;

}

}

#endif

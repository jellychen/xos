/**
 * @file function.h
 * @brief Provides a typed compile-once callable for source or register instructions.
 */

#ifndef XOS_ASM_FUNCTION_H
#define XOS_ASM_FUNCTION_H

#include "assembler.h"
#include "host/entry.h"
#include "translation.h"

#include <cassert>

namespace XOS::ASM {

template <typename Signature>
class Function;

/**
 * @brief Owns native code and a cached entry. Check the object once before calling it.
 * @details Function<int(int)> twice("return arg0 * 2;");
 * External objects and callback code must remain valid for all invocations.
 */
template <typename R, typename... Args>
class Function<R(Args...)> {
public:

    /**
     * @brief Compiles a function with typed scalar and by-value record arguments.
     * @param source Complete trusted program text.
     * @param bindings Objects and callables borrowed by the generated code.
     * @param level Optimization policy for this function.
     */
    explicit Function(
        std::string_view               source,
        std::initializer_list<Binding> bindings = {},
        Optimization                   level    = Optimization::NONE) noexcept {
        const auto translated = Detail::TranslateHost(
            source, bindings, parameters_, ScalarType<R>(), records_, Detail::Identity<R>(), level);
        if (translated.IsPacked()) {
            runner_ = Detail::Entry<R>::Select(translated.Workspace());
        }
        error_  = translated.Error();
        offset_ = translated.Offset();
        code_   = translated.Compile(level);
        entry_  = code_.Entry<NativeFunction>();
    }

    /**
     * @brief Compiles source without bindings at an explicit optimization level.
     * @param source Complete trusted numeric program.
     * @param level Optimization policy for this function.
     */
    explicit Function(std::string_view source, Optimization level) noexcept
        : Function(source, {}, level) {
    }

    /**
     * @brief Forwards a matching typed signature directly to a bound callable.
     * @param binding Non-owning callback descriptor. Its name is ignored.
     * @param level Optimization policy used when generating the entry.
     */
    explicit Function(const Binding& binding, Optimization level = Optimization::NONE) noexcept {
        Assembler program;
        if (!binding.Matches(parameters_, records_, ScalarType<R>(), Detail::Identity<R>())) {
            error_ = "Callback signature mismatch";
        } else if (binding.packed_) {
            SelectWorkspace();
            program.CallPacked(binding, 0).Return();
        } else {
            program.TailCall(binding);
        }
        code_  = program.Compile(level);
        entry_ = code_.Entry<NativeFunction>();
    }

    /**
     * @brief Compiles register instructions with a typed host entry.
     * @param program Trusted instructions using matching argument and result bit patterns.
     * @param level Optimization policy for this function.
     * @details Scalar register programs receive consecutive arguments up to r63.
     * CallPacked, record results and signatures exceeding the register file use
     * r0 for the argument array and r1 for record result storage.
     */
    template <std::size_t Capacity>
    explicit Function(
        const Assembler<Capacity>& program,
        Optimization               level = Optimization::NONE) noexcept {
        if (!program.Accepts(parameters_, records_, ScalarType<R>(), Detail::Identity<R>())) {
            error_ = "Packed callback signature mismatch";
            code_  = CompileFunction({}, level);
            return;
        }
        if (program.HasPackedCall() || sizeof...(Args) > 4 || ScalarType<R>() == Type::RECORD) {
            SelectWorkspace();
        }
        code_  = CompileRegisters(program, level);
        entry_ = code_.Entry<NativeFunction>();
    }

    /**
     * @brief Transfers the executable owner and invalidates the old cached entry.
     * @param other Function to take over.
     */
    Function(Function&& other) noexcept {
        *this = std::move(other);
    }

    /**
     * @brief Replaces this function after all existing calls finish.
     * @param other Function to transfer.
     * @return Updated owner.
     */
    Function& operator=(Function&& other) noexcept {
        if (this != &other) {
            code_   = std::move(other.code_);
            entry_  = std::exchange(other.entry_, nullptr);
            runner_ = std::exchange(other.runner_, nullptr);
            error_  = std::exchange(other.error_, nullptr);
            offset_ = std::exchange(other.offset_, 0);
        }
        return *this;
    }

    /**
     * @brief Checks the cached entry without attempting execution.
     * @return True when compilation succeeded.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return entry_ != nullptr;
    }

    /**
     * @brief Calls the cached native entry directly without runtime type lookup.
     * @param args Typed by-value arguments.
     * @return Converted native result.
     * @pre The function has compiled successfully and has not been moved from.
     */
    [[nodiscard]] R operator()(Args... args) const noexcept {
        assert(entry_);
        /*
         * The fixed ABI pads omitted arguments with zero words.
         */
        std::array<Word, sizeof...(Args) < 4 ? 4 : sizeof...(Args)> words{
            Detail::Argument(args)...};
        if (runner_) {
            return runner_(entry_, words.data());
        }
        if constexpr (std::is_void_v<R>) {
            entry_(words[0], words[1], words[2], words[3]);
        } else {
            return FromWord<R>(entry_(words[0], words[1], words[2], words[3]));
        }
    }

    /**
     * @brief Queries translation and native publication status.
     * @return READY on success or a failure status.
     */
    [[nodiscard]] Status GetStatus() const noexcept {
        return code_.GetStatus();
    }

    /**
     * @brief Explains source errors.
     * @return Static diagnostic, or null if parsing succeeded.
     */
    [[nodiscard]] const char* Error() const noexcept {
        return error_;
    }

    /**
     * @brief Locates a source error in the input.
     * @return Zero-based byte offset.
     */
    [[nodiscard]] std::size_t Offset() const noexcept {
        return offset_;
    }

private:

    /**
     * @brief Loads wide scalar inputs into consecutive registers for ordinary assembly.
     * @param program Trusted register program.
     * @param level Optimizer to apply to the complete register sequence.
     * @return Executable owner or an error.
     */
    template <std::size_t Capacity>
    [[nodiscard]] static Code CompileRegisters(
        const Assembler<Capacity>& program,
        Optimization               level) noexcept {
        if constexpr (
            sizeof...(Args) > 4 && sizeof...(Args) <= 64 && ScalarType<R>() != Type::RECORD) {
            if (!program.HasPackedCall() && !program.Instructions().empty()) {
                /*
                 * Load r0 last because it holds the address used for every other input.
                 */
                Assembler<Capacity + sizeof...(Args)> expanded;
                for (std::size_t i = sizeof...(Args); i-- > 0;) {
                    expanded.Emit(
                        {Opcode::LOAD64, static_cast<std::uint8_t>(i), 0, 0, i * sizeof(Word)});
                }
                for (const auto& instruction : program.Instructions()) {
                    expanded.Emit(instruction);
                }
                return expanded.Compile(level);
            }
        }
        return program.Compile(level);
    }

    /**
     * @brief Selects storage for a forwarded call or a register-level entry.
     */
    void SelectWorkspace() noexcept {
        if constexpr (ScalarType<R>() == Type::RECORD) {
            constexpr auto kWords = (sizeof(R) + sizeof(Word) - 1) / sizeof(Word);
            static_assert(kWords <= Detail::kWorkspaceLimit);
            runner_ = Detail::Entry<R>::Select(kWords);
        } else {
            runner_ = Detail::Entry<R>::Select(0);
        }
    }

    /**
     * @brief Permanent signature metadata used only during construction.
     */
    static constexpr std::array<Type, sizeof...(Args)> parameters_{ScalarType<Args>()...};
    static constexpr std::array<const Detail::Record*, sizeof...(Args)> records_{
        Detail::Identity<Args>()...};

    /**
     * @brief Optional extended entry for calls requiring temporary storage.
     */
    typename Detail::Entry<R>::Runner runner_ = nullptr;

    /**
     * @brief Sole owner of executable memory and cached borrowed entry.
     */
    Code            code_;
    NativeFunction* entry_ = nullptr;

    /**
     * @brief Static source error description and input byte offset.
     */
    const char* error_  = nullptr;
    std::size_t offset_ = 0;
};

}

#endif

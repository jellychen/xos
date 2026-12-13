/**
 * @file assembler.h
 * @brief Builds register programs with direct access to borrowed host state.
 */

#ifndef XOS_ASM_ASSEMBLER_H
#define XOS_ASM_ASSEMBLER_H

#include "binding.h"
#include "compiler.h"

namespace XOS::ASM {

/**
 * @brief Fixed-capacity builder for trusted instructions. Capacity counts expanded operations.
 * @details Write, Call and TailCall overwrite register 62. Host objects must remain alive at
 * stable addresses throughout execution. Methods and wide calls also reserve registers
 * 56 through 59. Wide register calls borrow the first count * 8 local bytes.
 * Assembly errors invalidate the entire program.
 */
template <std::size_t Capacity = 64>
class Assembler {
public:

    /**
     * @brief Appends a raw operation. CompileFunction checks its operands.
     * @param instruction Operation to append.
     * @return This builder.
     */
    Assembler& Emit(Instruction instruction) noexcept {
        if (size_ == Capacity) {
            failed_ = true;
        } else if (!failed_) {
            program_[size_++] = instruction;
        }
        return *this;
    }

    /**
     * @brief Reads a live numeric variable using its storage width and signedness.
     * @param destination Register receiving the value.
     * @param object Borrowed variable, possibly const.
     * @return This builder.
     */
    template <typename T>
    Assembler& Read(std::uint8_t destination, T& object) noexcept {
        const auto binding = Binding::Variable({}, object);
        Emit({Opcode::CONSTANT, destination, 0, 0, binding.address_});
        return Emit({Binding::Access(binding.type_, false), destination, destination});
    }

    /**
     * @brief Writes the low bits of a register into a mutable numeric object.
     * @param object Borrowed output variable.
     * @param source Register holding the matching representation, excluding register 62.
     * @return This builder.
     */
    template <typename T>
        requires(!std::is_const_v<T> && !std::is_volatile_v<T>)
    Assembler& Write(T& object, std::uint8_t source) noexcept {
        const auto binding = Binding::Variable({}, object);
        if (source == scratch_) {
            failed_ = true;
        }
        Emit({Opcode::CONSTANT, scratch_, 0, 0, binding.address_});
        return Emit({Binding::Access(binding.type_, true), 0, scratch_, source});
    }

    /**
     * @brief Calls a nonthrowing host function with consecutive argument words.
     * @param destination Register receiving the packed return value or zero for void.
     * @param first First argument register, at most 58 for a direct free function.
     * @return This builder.
     */
    template <auto Target>
    Assembler& Call(std::uint8_t destination, std::uint8_t first = 0) noexcept {
        return Call(Binding::Function<Target>({}), destination, first);
    }

    /**
     * @brief Returns the result of a nonthrowing host function directly.
     * @param first First argument register, at most 58 for a direct free function.
     * @return This builder.
     */
    template <auto Target>
    Assembler& TailCall(std::uint8_t first = 0) noexcept {
        return TailCall(Binding::Function<Target>({}), first);
    }

    /**
     * @brief Calls a free function, method or closure returning a scalar or void.
     * @param binding Borrowed callable with up to 32 argument words.
     * @param destination Result register.
     * @param first First consecutive input. Methods and wide inputs must end before r56.
     * @return This builder.
     */
    Assembler&
    Call(const Binding& binding, std::uint8_t destination, std::uint8_t first = 0) noexcept {
        return Invoke(binding, Opcode::CALL, destination, first);
    }

    /**
     * @brief Returns a callback result. Local argument arrays stay alive through the call.
     * @param binding Borrowed callable with a scalar or void result.
     * @param first First consecutive input register.
     * @return This builder.
     */
    Assembler& TailCall(const Binding& binding, std::uint8_t first = 0) noexcept {
        return Invoke(binding, Opcode::TAIL_CALL, 0, first);
    }

    /**
     * @brief Calls a packed binding using an external word array in r0.
     * @param binding Wide callback or callback returning a record.
     * @param destination Register receiving scalar bits or the output address.
     * @return This builder. Registers 2 and 62 are overwritten.
     * @pre For record returns r1 points to at least sizeof(result) writable bytes.
     */
    Assembler& CallPacked(const Binding& binding, std::uint8_t destination) noexcept {
        if (!binding.packed_ || !binding.IsValid() ||
            (packed_.packed_ &&
             !packed_.Matches(
                 binding.parameters_, binding.records_, binding.type_, binding.record_))) {
            failed_ = true;
            return *this;
        }
        packed_ = binding;
        Emit({Opcode::CONSTANT, 2, 0, 0, binding.context_});
        Emit({Opcode::CONSTANT, scratch_, 0, 0, binding.address_});
        return Emit({Opcode::CALL, destination, 0, scratch_});
    }

    /**
     * @brief Requests the external input array when used with a typed Function.
     * @return Whether the builder contains an explicit packed call.
     */
    [[nodiscard]] bool HasPackedCall() const noexcept {
        return packed_.packed_;
    }

    /**
     * @brief Checks explicit packed calls against the supplied typed entry.
     * @param parameters Types of all incoming argument words.
     * @param records Input record identities.
     * @param result Required result type.
     * @param output Expected result identity.
     * @return False if the supplied arrays would have an incompatible layout.
     */
    [[nodiscard]] bool Accepts(
        std::span<const Type>                  parameters,
        std::span<const Detail::Record* const> records,
        Type                                   result,
        const Detail::Record*                  output) const noexcept {
        return !HasPackedCall() || packed_.Matches(parameters, records, result, output);
    }

    /**
     * @brief Ends a control flow path.
     * @param source Register to return.
     * @return This builder.
     */
    Assembler& Return(std::uint8_t source = 0) noexcept {
        return Emit({Opcode::RETURN, 0, source});
    }

    /**
     * @brief Exposes the expanded instructions for evaluation or inspection.
     * @return Borrowed span, empty after overflow or scratch register conflict.
     */
    [[nodiscard]] std::span<const Instruction> Instructions() const& noexcept {
        return {program_.data(), failed_ ? 0 : size_};
    }

    [[nodiscard]] std::span<const Instruction> Instructions() const&& = delete;

    /**
     * @brief Compiles the expanded program. The result does not borrow this builder.
     * @param level Optimization policy for this compilation only.
     * @return Executable owner or a failure status.
     */
    [[nodiscard]] Code Compile(Optimization level = Optimization::NONE) const noexcept {
        return CompileFunction(Instructions(), level);
    }

private:

    /**
     * @brief Marshals consecutive words using the binding convention.
     * @param binding Callable descriptor.
     * @param opcode Normal or tail call.
     * @param destination Result register.
     * @param first First argument register.
     * @return This builder.
     */
    Assembler& Invoke(
        const Binding& binding,
        Opcode         opcode,
        std::uint8_t   destination,
        std::uint8_t   first) noexcept {
        using enum Opcode;
        if (!binding.IsValid() || binding.count_ < 0 || binding.count_ > 32 || binding.record_ ||
            first + 3 >= scratch_ ||
            ((binding.packed_ || binding.context_) && first + binding.count_ > 56)) {
            failed_ = true;
            return *this;
        }
        if (binding.packed_) {
            /*
             * A tail jump would invalidate the local array before the host reads it.
             */
            Emit({LOCAL, 56});
            for (int i = 0; i < binding.count_; ++i) {
                Emit(
                    {STORE64,
                     0,
                     56,
                     static_cast<std::uint8_t>(first + i),
                     static_cast<Word>(i) * 8});
            }
            Emit({CONSTANT, 58, 0, 0, binding.context_});
            first = 56;
        } else if (binding.context_) {
            Emit({CONSTANT, 56, 0, 0, binding.context_});
            for (int i = 0; i < binding.count_; ++i) {
                Emit(
                    {MOVE,
                     static_cast<std::uint8_t>(57 + i),
                     static_cast<std::uint8_t>(first + i)});
            }
            first = 56;
        }
        Emit({CONSTANT, scratch_, 0, 0, binding.address_});
        if (binding.packed_ && opcode == TAIL_CALL) {
            return Emit({CALL, 0, first, scratch_}).Return();
        }
        return Emit({opcode, destination, first, scratch_});
    }

    /**
     * @brief Temporary address register. Register 63 remains available for carry.
     */
    static constexpr std::uint8_t scratch_ = 62;

    /**
     * @brief A packed callback requires the typed caller to supply the array in r0.
     */
    Binding packed_{};

    /**
     * @brief Inline instruction buffer, committed length and sticky error flag.
     */
    std::array<Instruction, Capacity> program_{};
    std::size_t                       size_   = 0;
    bool                              failed_ = false;
};

}

#endif

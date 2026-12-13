/**
 * @file binding.h
 * @brief Binds typed host objects and functions to trusted source programs.
 */

#ifndef XOS_ASM_BINDING_H
#define XOS_ASM_BINDING_H

#include "host/adapter.h"

#include <algorithm>
#include <span>
#include <string_view>

namespace XOS::ASM {

/**
 * @brief Describes a named object or nonthrowing callback borrowed by compiled code.
 * @details The name must survive translation. The object or callback must survive all
 * invocations. Callers must synchronize concurrent reads and writes to shared objects.
 */
struct Binding {
    /**
     * @brief Source identifier and the process-local storage or callback address.
     */
    std::string_view name_;
    Word             address_;

    /**
     * @brief Variable type or function return type and variable write permission.
     */
    Type type_;
    bool writable_;

    /**
     * @brief Number of arguments, or minus one for an object, and argument types in order.
     */
    int                   count_ = -1;
    std::span<const Type> parameters_{};

    /**
     * @brief Borrowed receiver, optional result identity and argument identities.
     */
    Word                                   context_ = 0;
    const Detail::Record*                  record_  = nullptr;
    std::span<const Detail::Record* const> records_{};

    /**
     * @brief True for the input-array adapter, including all record returns.
     */
    bool packed_ = false;

    /**
     * @brief Validates a variable or callback layout before lowering any operands.
     * @return True for a consistent descriptor produced by a binding factory.
     */
    [[nodiscard]] bool IsValid() const noexcept {
        if (!address_ || type_ > Type::RECORD || (type_ == Type::RECORD) != (record_ != nullptr)) {
            return false;
        }
        if (count_ < 0) {
            return count_ == -1 && type_ != Type::VOID_VALUE && !record_ && !context_ && !packed_ &&
                   parameters_.empty() && records_.empty();
        }
        if (static_cast<std::size_t>(count_) != parameters_.size() ||
            records_.size() != parameters_.size() ||
            packed_ != (count_ > (context_ ? 3 : 4) || record_)) {
            return false;
        }
        for (int i = 0; i < count_; ++i) {
            if (parameters_[i] == Type::VOID_VALUE || parameters_[i] > Type::RECORD ||
                (parameters_[i] == Type::RECORD) != (records_[i] != nullptr)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Checks an exact typed signature for a direct callback or packed entry.
     * @param parameters Declared argument types.
     * @param records Identity of each record, null for scalars.
     * @param result Required return representation.
     * @param output Required result identity.
     * @return True if forwarding the input and output storage is safe.
     */
    [[nodiscard]] bool Matches(
        std::span<const Type>                  parameters,
        std::span<const Detail::Record* const> records,
        Type                                   result,
        const Detail::Record*                  output) const noexcept {
        return count_ >= 0 && IsValid() && type_ == result && record_ == output &&
               std::ranges::equal(parameters_, parameters) && std::ranges::equal(records_, records);
    }

    /**
     * @brief Exposes a live external numeric variable. Const objects are read-only.
     * @param name Identifier used by the program.
     * @param object Host storage borrowed for the entire lifetime of calls.
     * @return Non-owning binding descriptor.
     */
    template <typename T>
    [[nodiscard]] static Binding Variable(std::string_view name, T& object) noexcept {
        static_assert(!std::is_volatile_v<T> && ScalarType<T>() != Type::RECORD);
        return {
            name,
            reinterpret_cast<Word>(std::addressof(object)),
            ScalarType<T>(),
            !std::is_const_v<T>};
    }

    /**
     * @brief Binds a nonthrowing free function with a fixed C++ signature.
     * @param name Source identifier.
     * @return Descriptor pointing to a type-safe native adapter.
     */
    template <auto Target>
    [[nodiscard]] static Binding Function(std::string_view name) noexcept {
        static_assert(Target != nullptr);
        return Bind<Target, void>(name, 0, Target);
    }

    /**
     * @brief Binds a member function to a stable object, preserving const qualification.
     * @param name Source identifier.
     * @param object Receiver borrowed until the last invocation has finished.
     * @return Non-owning method descriptor.
     */
    template <auto Target, typename T>
    [[nodiscard]] static Binding Method(std::string_view name, T& object) noexcept {
        static_assert(Target != nullptr && std::is_member_function_pointer_v<decltype(Target)>);
        return Bind<Target, T>(name, reinterpret_cast<Word>(std::addressof(object)), Target);
    }

    /**
     * @brief Borrows a named capturing lambda or functor with a single call operator.
     * @param name Source identifier.
     * @param callable Stable lvalue whose captures remain valid throughout execution.
     * @return Non-owning callable descriptor.
     */
    template <typename T>
    [[nodiscard]] static Binding Function(std::string_view name, T& callable) noexcept {
        return Method<&std::remove_cv_t<T>::operator()>(name, callable);
    }

    /**
     * @brief Selects the exact host storage width for a variable.
     * @param type External object type.
     * @param store True for writing to the object.
     * @return Matching memory operation.
     */
    static constexpr Opcode Access(Type type, bool store) noexcept {
        using enum Opcode;
        switch (type) {
        case Type::U8:  return store ? STORE8 : LOAD8;
        case Type::I8:  return store ? STORE8 : LOAD_S8;
        case Type::U16: return store ? STORE16 : LOAD16;
        case Type::I16: return store ? STORE16 : LOAD_S16;
        case Type::I32: return store ? STORE32 : LOAD_S32;
        case Type::U32:
        case Type::F32: return store ? STORE32 : LOAD32;
        default:        return store ? STORE64 : LOAD64;
        }
    }

private:

    /**
     * @brief Extracts the signature of a free function.
     * @param name Identifier.
     * @param context Zero for free functions.
     * @param target Nonthrowing function used for deduction.
     * @return Binding with permanent argument metadata.
     */
    template <auto Target, typename T, typename R, typename... Args>
    static Binding Bind(
        std::string_view name,
        Word             context,
        [[maybe_unused]] R (*target)(Args...) noexcept) noexcept {
        return Describe<Target, T, R, Args...>(name, context);
    }

    /**
     * @brief Extracts a mutable method signature.
     * @param name Identifier.
     * @param context Borrowed receiver address.
     * @param target Method used for deduction.
     * @return Callable descriptor.
     */
    template <auto Target, typename T, typename C, typename R, typename... Args>
    static Binding Bind(
        std::string_view name,
        Word             context,
        [[maybe_unused]] R (C::*target)(Args...) noexcept) noexcept {
        return Describe<Target, T, R, Args...>(name, context);
    }

    /**
     * @brief Extracts a const method signature.
     * @param name Identifier.
     * @param context Borrowed receiver address.
     * @param target Method used for deduction.
     * @return Callable descriptor.
     */
    template <auto Target, typename T, typename C, typename R, typename... Args>
    static Binding Bind(
        std::string_view name,
        Word             context,
        [[maybe_unused]] R (C::*target)(Args...) const noexcept) noexcept {
        return Describe<Target, T, R, Args...>(name, context);
    }

    /**
     * @brief Specializes the adapter and its immutable type metadata.
     * @param name Identifier.
     * @param context Receiver address or zero.
     * @return Descriptor referencing only permanent metadata and the borrowed receiver.
     */
    template <auto Target, typename T, typename R, typename... Args>
    static Binding Describe(std::string_view name, Word context) noexcept {
        using Callback = Detail::Adapter<Target, T, R, Args...>;
        static constexpr std::array<Type, sizeof...(Args)> kTypes{ScalarType<Args>()...};
        static constexpr std::array<const Detail::Record*, sizeof...(Args)> kRecords{
            Detail::Identity<Args>()...};
        return {
            name,
            reinterpret_cast<Word>(&Callback::Invoke),
            ScalarType<R>(),
            false,
            sizeof...(Args),
            kTypes,
            context,
            Detail::Identity<R>(),
            kRecords,
            Callback::packed_};
    }
};

}

#endif

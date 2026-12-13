/**
 * @file translation.cc
 * @brief Translates a source function using an independent parser per invocation.
 */

#include "translation.h"

#include "parser.h"

namespace XOS::ASM {

/**
 * @brief Resolves all symbols before returning a register program.
 * @param source Borrowed numeric source.
 * @param bindings Borrowed descriptions of external variables and functions.
 * @return Translation owning its instruction storage.
 */
Translation Translate(std::string_view source, std::span<const Binding> bindings) noexcept {
    constexpr Type kWords[] = {Type::U64, Type::U64, Type::U64, Type::U64};
    return Detail::Parser{}.Run(source, bindings, kWords, Type::VOID_VALUE);
}

/**
 * @brief Resolves the typed function signature during translation.
 * @param source Borrowed function text.
 * @param bindings External symbols resolved by address.
 * @param parameters Scalar argument types.
 * @param result Required return representation.
 * @param level Typed forwarding policy. Use the same level when compiling the result.
 * @details Check IsPacked before execution. Packed entries accept a writable input
 * word array in r0 and Workspace() scratch words in r1. Function supplies both.
 * @return Typed register program or first diagnostic.
 */
Translation TranslateTyped(
    std::string_view         source,
    std::span<const Binding> bindings,
    std::span<const Type>    parameters,
    Type                     result,
    Optimization             level) noexcept {
    return Detail::Parser{}.Run(source, bindings, parameters, result, true, {}, nullptr, level);
}

/**
 * @brief Checks the complete typed host signature while lowering calls.
 * @param source Complete trusted function.
 * @param bindings Borrowed names and addresses.
 * @param parameters Ordered argument types.
 * @param result Return type.
 * @param records Record identities in argument order.
 * @param output Required result identity.
 * @param level Optimization policy for typed argument forwarding.
 * @return Independent program or translation diagnostic.
 */
Translation Detail::TranslateHost(
    std::string_view               source,
    std::span<const Binding>       bindings,
    std::span<const Type>          parameters,
    Type                           result,
    std::span<const Record* const> records,
    const Record*                  output,
    Optimization                   level) noexcept {
    return Parser{}.Run(source, bindings, parameters, result, true, records, output, level);
}

}

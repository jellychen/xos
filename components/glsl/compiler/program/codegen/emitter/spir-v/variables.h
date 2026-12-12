/**
 * @file variables.h
 * @brief Lowers Vulkan interfaces, descriptor blocks and function storage.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_VARIABLES_H
#define XOS_GLSL_EMITTER_SPIR_V_VARIABLES_H

#include "types.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Identifies an address and the storage class inherited by derived pointers.
 */
struct Address {
    /**
     * @brief Result ID of the pointer.
     */
    Word id_;

    /**
     * @brief SPIR-V storage class.
     */
    Word storage_;
};

/**
 * @brief Declares storage in the section required by its lifetime.
 * @param module Translation state.
 * @param symbol Bound symbol.
 * @param type Pointee type ID.
 * @param storage Storage class.
 * @return Variable pointer ID.
 */
Word Variable(Module& module, const IrSymbol& symbol, Word type, Word storage);

/**
 * @brief Identifies ray transform views that transpose an input on load.
 * @param type Resolved symbol type.
 * @return True for the three-column aliases.
 */
bool TransposedInput(const IrType& type) noexcept;

/**
 * @brief Looks up a variable or materializes a referenced built-in.
 * @param module Translation state.
 * @param symbol Resolved symbol.
 * @return Pointer and storage class.
 * @throws Codegen::Diagnostic For unsupported or unbound symbols.
 */
Address Lookup(Module& module, const IrSymbol& symbol);

/**
 * @brief Registers one global before lowering function bodies.
 * @param module Translation state.
 * @param declaration Global or block declaration.
 * @throws Codegen::Diagnostic For missing locations, bindings or unsupported storage.
 */
void Global(Module& module, const Declaration& declaration);

/**
 * @brief Finishes transform feedback strides after resolving all output variables.
 * @param module Translation state with assigned entry point ID.
 */
void FinishFeedback(Module& module);

}

#endif

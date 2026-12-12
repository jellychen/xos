/**
 * @file sp-declarator.cc
 * @brief Completes a named declarator with its own array shape and initializer.
 */

#include "sp-state.h"
#include "sp-expression-precision.h"
#include "sp-value-type.h"

namespace GLSL {

namespace {

/**
 * @brief Detects references to runtime values without assuming all constants fold.
 * @param node Initializer subtree remaining after parser constant folding.
 * @return True when an expression reads mutable storage or invokes a user function.
 */
bool RuntimeInitializer(const IrNode& node) noexcept {
    if (const auto* symbol = node.As<IrSymbol>()) {
        const auto& q = symbol->type_.qualifier_;
        return symbol->id_ && !q.spec_constant_ && q.storage_ != IrStorageQualifier::EvqConst;
    }
    if (const auto* group = node.As<IrAggregate>(); group && group->syntax_ == IrSyntaxKind::CALL &&
                                                    group->op_ == IrOperatorKind::EOpFunctionCall) {
        return true;
    }
    for (auto* entry = node.GetChild(); entry; entry = entry->GetSibling()) {
        if (entry->GetTarget() && RuntimeInitializer(*entry->GetTarget())) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Checks whether a second declaration supplies a size for the same array binding.
 * @param prior Type of the earlier object.
 * @param next Type after applying the later declaration's dimensions and initializer.
 * @return Whether the original descriptor can be updated in place.
 */
bool CompletesArray(const IrType& prior, const IrType& next) noexcept {
    if (prior.array_sizes_ == nullptr || prior.qualifier_.storage_ != next.qualifier_.storage_) {
        return false;
    }
    const auto& old       = prior.array_sizes_->sizes_;
    const auto& new_sizes = next.array_sizes_->sizes_;
    if (old.empty() || old.front().size_ != 0 || old.front().node_ != nullptr ||
        new_sizes.front().size_ == 0 || old.size() != new_sizes.size()) {
        return false;
    }
    for (std::size_t i = 1; i < old.size(); ++i) {
        if (old[i].size_ != new_sizes[i].size_ ||
            (old[i].node_ != new_sizes[i].node_ &&
             ((old[i].node_ != nullptr && old[i].node_->type_.qualifier_.spec_constant_) ||
              (new_sizes[i].node_ != nullptr &&
               new_sizes[i].node_->type_.qualifier_.spec_constant_)))) {
            return false;
        }
    }
    auto element         = prior;
    element.array_sizes_ = next.array_sizes_;
    return SpSameValueType(element, next);
}

/**
 * @brief Completes unspecified declaration extents from a matching initialized array.
 * @param declared Declaration type to complete.
 * @param initialized Initializer type with resolved array size.
 */
void InferArray(IrType& declared, const IrType& initialized) {
    if (declared.array_sizes_ == nullptr || initialized.array_sizes_ == nullptr) {
        return;
    }
    const auto& written  = declared.array_sizes_->sizes_;
    const auto& inferred = initialized.array_sizes_->sizes_;
    if (written.empty() || written.size() != inferred.size()) {
        return;
    }
    bool missing = false;
    for (std::size_t dimension = 0; dimension < written.size(); ++dimension) {
        if (written[dimension].size_ == 0 && written[dimension].node_ == nullptr &&
            inferred[dimension].size_ != 0) {
            missing = true;
        } else if (
            written[dimension].size_ != inferred[dimension].size_ ||
            (written[dimension].node_ != nullptr &&
             (written[dimension].size_ == 0 ||
              written[dimension].node_->type_.qualifier_.spec_constant_) &&
             written[dimension].node_ != inferred[dimension].node_)) {
            return;
        }
    }
    if (missing) {
        auto candidate         = declared;
        candidate.array_sizes_ = initialized.array_sizes_;
        if (SpSameValueType(initialized, candidate)) {
            declared.array_sizes_ = initialized.array_sizes_;
        }
    }
}

}

/**
 * @brief Preserves shared base metadata while building each declaration's outer array dimensions.
 * @param name Identifier token.
 * @param type Qualified type from the common declaration prefix.
 * @param initializer Whether the surrounding production permits an initializer.
 * @return Name, dimensions and optional initializer under one declarator.
 */
IrAggregate*
ParserState::ParseDeclarator(const ParserToken& name, const IrType& type, bool initializer) {
    using K                 = LexTokenKind;
    auto* declaration       = Aggregate(name, IrSyntaxKind::DECLARATOR);
    auto* symbol            = Symbol(name);
    using S                 = IrStorageQualifier;
    const auto storageClass = type.qualifier_.storage_;
    const bool mesh_indices =
        symbol->type_.qualifier_.built_in_ == IrBuiltInVariable::EbvPrimitiveIndicesNV;
    const auto builtin   = symbol->type_.qualifier_.built_in_;
    const auto storage   = symbol->type_.qualifier_.storage_;
    const auto precision = symbol->type_.qualifier_.precision_;
    if (Text(name).starts_with("gl_") && builtin == IrBuiltInVariable::EbvNone &&
        (function_scope_ ||
         (scope_level_ == 0 && type.basic_type_ != IrBasicType::EbtBlock &&
          storageClass != S::EvqVaryingIn && storageClass != S::EvqVaryingOut))) {
        Fail("Reserved built-in identifier");
    }
    symbol->id_   = next_symbol_++;
    symbol->type_ = type;
    if (scope_level_ == 0 && builtin != IrBuiltInVariable::EbvNone &&
        type.qualifier_.spirv_decorate_ == nullptr) {
        // Redeclaring a built-in changes selected layouts and interpolation, not its precision.
        symbol->type_.qualifier_.precision_ = precision;
    }
    if (mesh_indices) {
        symbol->type_.qualifier_.built_in_ = IrBuiltInVariable::EbvPrimitiveIndicesNV;
    } else if (
        scope_level_ == 0 && builtin == IrBuiltInVariable::EbvFragStencilRef &&
        type.qualifier_.storage_ == IrStorageQualifier::EvqVaryingOut) {
        symbol->type_.qualifier_.built_in_ = builtin;
        symbol->type_.qualifier_.storage_  = storage;
    } else if (
        scope_level_ == 0 && storage == type.qualifier_.storage_ &&
        (storage == IrStorageQualifier::EvqVaryingIn ||
         storage == IrStorageQualifier::EvqVaryingOut)) {
        // An explicit varying declaration can refine a built-in's type and interpolation.
        symbol->type_.qualifier_.built_in_ = builtin;
    }
    if (initializer && (type.coopmat_khr_ || type.coopmat_nv_ || type.coopvec_nv_)) {
        SpirvModule().vulkan_memory_model_ = true;
    }
    Attach(*declaration, symbol);
    if (Kind() == K::LEFT_BRACKET) {
        symbol->type_.array_sizes_ = ParseArraySpecifier(*declaration, type.array_sizes_);
    } else if (
        type.array_sizes_ != nullptr && !type.array_sizes_->sizes_.empty() &&
        type.array_sizes_->sizes_.front().node_ == nullptr &&
        type.array_sizes_->sizes_.front().size_ == 0) {
        // A type-level [] can apply to multiple names. Complete each object's descriptor
        // independently when a later declaration or stage layout supplies its extent.
        auto* shape                = arena_.Make<IrArraySizes>(arena_.Resource());
        shape->sizes_              = type.array_sizes_->sizes_;
        symbol->type_.array_sizes_ = shape;
    }
    if (symbol->type_.array_sizes_ != nullptr) {
        ResolveStageArray(symbol->type_);
    }
    if (symbol->type_.basic_type_ == IrBasicType::EbtAtomicUint) {
        ResolveAtomicOffset(symbol->type_, true);
    }

    const bool initialize       = initializer && Match(K::ASSIGN);
    const bool emptyInitializer = initialize && Kind() == K::LEFT_BRACE &&
                                  (current_.extensions_ & EXT_NULL_INITIALIZER) &&
                                  NextKind() == K::RIGHT_BRACE;
    if (initialize && (storageClass == S::EvqVaryingIn || storageClass == S::EvqBuffer ||
                       (storageClass == S::EvqShared && !emptyInitializer) ||
                       (storageClass == S::EvqUniform && essl_))) {
        Fail("Storage qualifier does not permit an initializer");
    }
    if (emptyInitializer) {
        // Null initialization is a property of the declaration. It needs neither an
        // assignment expression nor a flattened array of zero components.
        Take();
        Take();
        symbol->type_.qualifier_.null_init_ = true;
    } else if (initialize) {
        auto*      value = ParseInitializer(&symbol->type_);
        const bool constantRequired =
            essl_ && (storageClass == S::EvqConst ||
                      (!scope_level_ && !(name.extensions_ & EXT_NON_CONSTANT_INITIALIZERS)));
        if (constantRequired && RuntimeInitializer(*value)) {
            Fail("Initializer must be a constant expression");
        }
        InferArray(symbol->type_, value->type_);
        declaration->initializer_no_contraction_ = SpAssignmentNoContraction(value->type_);
        auto&       qualifier                    = symbol->type_.qualifier_;
        const auto* constant                     = value->As<IrConstantUnion>();
        if ((qualifier.storage_ == IrStorageQualifier::EvqConst ||
             qualifier.storage_ == IrStorageQualifier::EvqUniform) &&
            SpSameValueType(symbol->type_, value->type_)) {
            // The declared default and the expression that computes it are both
            // arena-owned. A use of the symbol can refer to either without copying.
            if (constant != nullptr) {
                symbol->const_array_ = constant->const_array_;
            } else if (value->type_.qualifier_.spec_constant_) {
                qualifier.spec_constant_ = true;
                symbol->const_subtree_   = value;
            }
        }

        // A runtime const local is read-only and still needs an executable assignment.
        if (qualifier.storage_ == IrStorageQualifier::EvqConst && scope_level_ != 0 &&
            constant == nullptr && !value->type_.qualifier_.spec_constant_) {
            qualifier.storage_ = IrStorageQualifier::EvqConstReadOnly;
        }
        if (symbol->const_array_.IsUnallocated() && symbol->const_subtree_ == nullptr &&
            (qualifier.precision_ != IrPrecisionQualifier::EpqNone ||
             value->type_.qualifier_.precision_ != IrPrecisionQualifier::EpqNone)) {
            declaration->operation_precision_ = SpResolveBinaryPrecision(
                symbol->type_.basic_type_, IrOperatorKind::EOpAssign, qualifier.precision_, *value);
        }
        Attach(*declaration, value);
    }
    // The name enters scope after its initializer. Earlier comma-separated declarations
    // are already visible, as are matching names in enclosing scopes or function overloads.
    const auto spelling     = Text(name);
    bool       block_member = false;
    if (auto* shape = symbol->type_.array_sizes_;
        shape != nullptr && !shape->sizes_.empty() && shape->sizes_.front().size_ != 0) {
        const auto* binding = Find(spelling);
        if (binding == nullptr && scope_level_ == 0 && spelling.substr(0, 3) == "gl_") {
            block_member = CompleteBuiltinInterfaceArray(*symbol);
        }
        if (binding != nullptr && !binding->type_name_ && binding->scope_level_ == scope_level_) {
            auto* prior = binding->declaration_->As<IrSymbol>();
            if (prior != nullptr && CompletesArray(prior->type_, symbol->type_)) {
                auto& sizes                = *prior->type_.array_sizes_;
                sizes.sizes_.front()       = shape->sizes_.front();
                sizes.implicitly_sized_    = false;
                sizes.implicit_array_size_ = 0;
                sizes.variably_indexed_    = false;
                symbol->id_                = prior->id_;
                symbol->type_              = prior->type_;
                symbol->redeclaration_     = true;
                if (symbol->const_array_.Size() != 0 || symbol->const_subtree_ != nullptr) {
                    prior->const_array_   = symbol->const_array_;
                    prior->const_subtree_ = symbol->const_subtree_;
                }
            }
        }
    }
    if (!symbol->redeclaration_ && !block_member) {
        Bind(spelling, *symbol, false);
    }
    declaration->type_ = symbol->type_;
    Finish(*declaration);
    return declaration;
}

}

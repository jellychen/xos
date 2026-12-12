/**
 * @file sp-type-qualifier.cc
 * @brief Parses storage, interpolation, precision and extension qualifiers in source order.
 */

#include "sp-state.h"

namespace GLSL {

namespace {

using K = LexTokenKind;
using S = IrStorageQualifier;
using P = IrPrecisionQualifier;

/**
 * @brief Orders the legacy qualifier groups before relaxed qualifier ordering.
 * @param kind Qualifier token being consumed.
 * @return Increasing grammar position, or zero for an unranked extension.
 */
unsigned QualifierOrder(K kind) noexcept {
    switch (kind) {
    case K::KW_INVARIANT:     return 1;
    case K::KW_FLAT:
    case K::KW_SMOOTH:
    case K::KW_NOPERSPECTIVE: return 2;
    case K::KW_CENTROID:
    case K::KW_SAMPLE:
    case K::KW_PATCH:         return 3;
    case K::KW_CONST:
    case K::KW_ATTRIBUTE:
    case K::KW_VARYING:
    case K::KW_UNIFORM:
    case K::KW_BUFFER:
    case K::KW_SHARED:
    case K::KW_IN:
    case K::KW_OUT:
    case K::KW_INOUT:         return 4;
    case K::KW_LOWP:
    case K::KW_MEDIUMP:
    case K::KW_HIGHP:         return 5;
    default:                  return 0;
    }
}

/**
 * @brief Applies qualifiers directly represented by the IR while preserving each source token.
 * @param kind Candidate qualifier.
 * @param q Qualifier payload receiving normalized values.
 * @return True if the token belongs to the qualifier production.
 */
bool Qualify(K kind, IrQualifier& q) noexcept {
    switch (kind) {
    case K::KW_CONST:                   q.storage_ = S::EvqConst; break;
    case K::KW_IN:                      q.storage_ = S::EvqIn; break;
    case K::KW_OUT:                     q.storage_ = S::EvqOut; break;
    case K::KW_INOUT:                   q.storage_ = S::EvqInOut; break;
    case K::KW_UNIFORM:                 q.storage_ = S::EvqUniform; break;
    case K::KW_TILE_IMAGE_EXT:          q.storage_ = S::EvqTileImageEXT; break;
    case K::KW_BUFFER:                  q.storage_ = S::EvqBuffer; break;
    case K::KW_SHARED:                  q.storage_ = S::EvqShared; break;
    case K::KW_ATTRIBUTE:               q.storage_ = S::EvqVaryingIn; break;
    case K::KW_VARYING:                 q.storage_ = S::EvqVaryingOut; break;
    case K::KW_LOWP:                    q.precision_ = P::EpqLow; break;
    case K::KW_MEDIUMP:                 q.precision_ = P::EpqMedium; break;
    case K::KW_HIGHP:                   q.precision_ = P::EpqHigh; break;
    case K::KW_INVARIANT:               q.invariant_ = true; break;
    case K::KW_PRECISE:                 q.no_contraction_ = true; break;
    case K::KW_FLAT:                    q.flat_ = true; break;
    case K::KW_SMOOTH:                  q.smooth_ = true; break;
    case K::KW_NOPERSPECTIVE:           q.nopersp_ = true; break;
    case K::KW_CENTROID:                q.centroid_ = true; break;
    case K::KW_SAMPLE:                  q.sample_ = true; break;
    case K::KW_PATCH:                   q.patch_ = true; break;
    case K::KW_EXPLICIT_INTERP_AMD:     q.explicit_interp_ = true; break;
    case K::KW_NONUNIFORM_EXT:          q.non_uniform_ = true; break;
    case K::KW_PERVERTEX_NV:            q.pervertex_nv_ = true; break;
    case K::KW_PERVERTEX_EXT:           q.pervertex_ext_ = true; break;
    case K::KW_PERPRIMITIVE_EXT:
    case K::KW_PERPRIMITIVE_NV:         q.per_primitive_nv_ = true; break;
    case K::KW_PERVIEW_NV:              q.per_view_nv_ = true; break;
    case K::KW_TASK_NV:                 q.per_task_nv_ = true; break;
    case K::KW_RESTRICT:                q.restrict_ = true; break;
    case K::KW_READONLY:                q.readonly_ = true; break;
    case K::KW_WRITEONLY:               q.writeonly_ = true; break;
    case K::KW_COHERENT:                q.coherent_ = true; break;
    case K::KW_VOLATILE:                q.volatil_ = true; break;
    case K::KW_DEVICECOHERENT:          q.devicecoherent_ = true; break;
    case K::KW_QUEUEFAMILYCOHERENT:     q.queuefamilycoherent_ = true; break;
    case K::KW_WORKGROUPCOHERENT:       q.workgroupcoherent_ = true; break;
    case K::KW_SUBGROUPCOHERENT:        q.subgroupcoherent_ = true; break;
    case K::KW_SHADERCALLCOHERENT:      q.shadercallcoherent_ = true; break;
    case K::KW_NONPRIVATE:              q.nonprivate_ = true; break;
    case K::KW_NONTEMPORAL:             q.nontemporal_ = true; break;
    case K::KW_RAY_PAYLOAD_EXT:
    case K::KW_RAY_PAYLOAD_NV:          q.storage_ = S::EvqPayload; break;
    case K::KW_RAY_PAYLOAD_IN_EXT:
    case K::KW_RAY_PAYLOAD_IN_NV:       q.storage_ = S::EvqPayloadIn; break;
    case K::KW_HIT_ATTRIBUTE_EXT:
    case K::KW_HIT_ATTRIBUTE_NV:        q.storage_ = S::EvqHitAttr; break;
    case K::KW_HIT_OBJECT_ATTRIBUTE_NV: q.storage_ = S::EvqHitObjectAttrNV; break;
    case K::KW_CALLABLE_DATA_EXT:
    case K::KW_CALLABLE_DATA_NV:        q.storage_ = S::EvqCallableData; break;
    case K::KW_CALLABLE_DATA_IN_EXT:
    case K::KW_CALLABLE_DATA_IN_NV:     q.storage_ = S::EvqCallableDataIn; break;
    case K::KW_TASK_PAYLOAD_SHARED_EXT: q.storage_ = S::EvqtaskPayloadSharedEXT; break;
    case K::KW_SPIRV_BY_REFERENCE:      q.spirv_by_reference_ = true; break;
    case K::KW_SPIRV_LITERAL:           q.spirv_literal_ = true; break;
    default:                            return false;
    }

    return true;
}

/**
 * @brief Detects qualifiers that may carry a parenthesized argument list.
 * @param kind Lookahead kind.
 * @return Whether the qualifier has a dedicated operand production.
 */
bool HasArguments(K kind) noexcept {
    switch (kind) {
    case K::KW_LAYOUT:
    case K::KW_SUBROUTINE:
    case K::KW_SPIRV_INSTRUCTION:
    case K::KW_SPIRV_EXECUTION_MODE:
    case K::KW_SPIRV_EXECUTION_MODE_ID:
    case K::KW_SPIRV_STORAGE_CLASS:
    case K::KW_SPIRV_DECORATE:
    case K::KW_SPIRV_DECORATE_ID:
    case K::KW_SPIRV_DECORATE_STRING:   return true;
    default:                            return false;
    }
}

}

/**
 * @brief Checks storage, modifier or structured prefix without consuming the active token.
 * @param kind Candidate token kind.
 * @return Whether a type can begin with this qualifier.
 */
bool ParserState::IsQualifier(K kind) noexcept {
    IrQualifier scratch;
    return HasArguments(kind) || Qualify(kind, scratch);
}

/**
 * @brief Retains all qualifier spellings and applies directly representable flags.
 * @param owner Type or standalone qualifier declaration receiving syntax and normalized values.
 * @param global Whether this declaration uses the external storage default.
 * @return Whether the optional qualifier list was present.
 */
bool ParserState::ParseQualifiers(IrAggregate& owner, bool global) {
    bool       found     = false;
    bool       has_const = false;
    bool       has_in    = false;
    const bool ordered =
        essl_ ? language_version_ < 310
              : (language_version_ < 420 && !(current_.extensions_ & ARB_SHADING_LANGUAGE_420PACK));
    unsigned previous = 0;
    while (IsQualifier(Kind())) {
        if (ordered) {
            const auto order = QualifierOrder(Kind());
            if (order && order < previous) {
                Fail("Invalid qualifier order for this language version");
            }
            if (order) {
                previous = order;
            }
        }
        found         = true;
        auto& storage = owner.type_.qualifier_.storage_;
        if (global && (storage == S::EvqTemporary || storage == S::EvqGlobal)) {
            // In the native qualifier merge, only a precision qualifier inherits global storage.
            const auto kind = Kind();
            const bool precision =
                kind == K::KW_LOWP || kind == K::KW_MEDIUMP || kind == K::KW_HIGHP;
            storage = precision ? S::EvqGlobal : S::EvqTemporary;
        }
        if (Kind() == K::KW_LAYOUT) {
            ParseLayoutQualifier(owner);
            continue;
        }

        const auto token = Take();
        has_const |= token.Kind() == K::KW_CONST;
        has_in |= token.Kind() == K::KW_IN;
        has_precise_ |= token.Kind() == K::KW_PRECISE;
        Qualify(token.Kind(), owner.type_.qualifier_);
        if (token.Kind() == K::KW_VARYING && stage_ == IrShaderStage::EShLangFragment) {
            owner.type_.qualifier_.storage_ = S::EvqVaryingIn;
        }

        if (!HasArguments(token.Kind()) ||
            (token.Kind() == K::KW_SUBROUTINE && Kind() != K::LEFT_PAREN)) {
            Attach(owner, Symbol(token));
            continue;
        }

        auto* syntax  = Aggregate(token, IrSyntaxKind::QUALIFIER);
        syntax->name_ = Text(token);
        Require(K::LEFT_PAREN);
        do {
            Attach(*syntax, ParseSpirvOperand());
        } while (Match(K::COMMA));

        Require(K::RIGHT_PAREN);
        ApplySpirvQualifier(token.Kind(), *syntax, owner);
        Finish(*syntax);
        Attach(owner, syntax);
    }

    if (has_const && has_in) {
        owner.type_.qualifier_.storage_ = S::EvqConstReadOnly;
    }

    return found;
}
}

/**
 * @file sp-precision-declaration.cc
 * @brief Applies scoped precision defaults to GLSL and ESSL declarations.
 */

#include "sp-precision-default.h"
#include "sp-state.h"
#include "sp-expression-precision.h"

namespace GLSL {

namespace {

using B = IrBasicType;
using D = IrSamplerDim;
using P = IrPrecisionQualifier;

/**
 * @brief Distinguishes the sampler classes that have separate precision defaults.
 * @param sampler Sampled scalar type, dimension and resource traits.
 * @return Key in the pinned frontend's sampler precision domain.
 */
unsigned SamplerPrecisionKey(const IrSampler& sampler) noexcept {
    const auto shape = static_cast<unsigned>(sampler.type_) * static_cast<unsigned>(D::EsdNumDims) +
                       static_cast<unsigned>(sampler.dim_);
    const unsigned flags =
        (static_cast<unsigned>(sampler.arrayed_) << 4) | (static_cast<unsigned>(sampler.ms_) << 3) |
        (static_cast<unsigned>(sampler.image_) << 2) |
        (static_cast<unsigned>(sampler.shadow_) << 1) | static_cast<unsigned>(sampler.external_);
    return (shape << 5) + flags;
}

}

/**
 * @brief Retains a scalar or sampler precision default for the current scope.
 * @param type Type and precision named by the source declaration.
 */
void ParserState::SetDefaultPrecision(const IrType& type) {
    const auto basic     = type.basic_type_;
    const auto precision = type.qualifier_.precision_;
    const bool sampler   = basic == B::EbtSampler;
    if (precision == P::EpqNone ||
        (!sampler && ((basic != B::EbtFloat && basic != B::EbtInt) || type.vector_size_ != 1 ||
                      type.matrix_cols_ != 0 || type.vector1_ || type.array_sizes_ != nullptr))) {
        return;
    }

    if (sampler) {
        // The reference retains sampler declarations for the rest of this shader.
        const auto key = SamplerPrecisionKey(type.sampler_);
        for (auto* entry = sampler_precision_top_; entry != nullptr; entry = entry->previous_) {
            if (entry->key_ == key) {
                entry->precision_ = precision;
                return;
            }
        }
        sampler_precision_top_ = arena_.Make<ParserPrecisionDefault>(
            ParserPrecisionDefault{sampler_precision_top_, key, 0, precision});
        return;
    }

    // Scalar defaults are direct lookups. Only a nested override needs an undo record.
    const unsigned slot   = basic == B::EbtFloat ? 0 : 1;
    auto&          active = scalar_precisions_[slot];
    if (scope_level_ != 0 && active != precision) {
        auto* saved = scalar_precision_top_;
        while (saved != nullptr && saved->scope_ == scope_level_ && saved->key_ != slot) {
            saved = saved->previous_;
        }
        if (saved == nullptr || saved->scope_ != scope_level_) {
            scalar_precision_top_ = arena_.Make<ParserPrecisionDefault>(
                ParserPrecisionDefault{scalar_precision_top_, slot, scope_level_, active});
        }
    }
    active = precision;
}

/**
 * @brief Restores the precision defaults visible before the current scope.
 */
void ParserState::RestorePrecisionScope() noexcept {
    while (scalar_precision_top_ != nullptr && scalar_precision_top_->scope_ == scope_level_) {
        scalar_precisions_[scalar_precision_top_->key_] = scalar_precision_top_->precision_;
        scalar_precision_top_                           = scalar_precision_top_->previous_;
    }
}

/**
 * @brief Resolves a type's effective declared precision in ESSL or Vulkan mode.
 * @param type Parsed type whose explicit precision, if present, takes precedence.
 */
void ParserState::ApplyDefaultPrecision(IrType& type) const noexcept {
    auto&      precision = type.qualifier_.precision_;
    const auto basic     = type.basic_type_;
    if (precision != P::EpqNone ||
        (basic != B::EbtFloat && basic != B::EbtInt && basic != B::EbtUint &&
         basic != B::EbtSampler && basic != B::EbtAtomicUint)) {
        return;
    }

    if (basic == B::EbtSampler && sampler_precision_top_ != nullptr) {
        const auto key = SamplerPrecisionKey(type.sampler_);
        for (auto* entry = sampler_precision_top_; entry != nullptr; entry = entry->previous_) {
            if (entry->key_ == key) {
                precision = entry->precision_;
                return;
            }
        }
    } else if (basic != B::EbtSampler && basic != B::EbtAtomicUint) {
        precision = scalar_precisions_[basic == B::EbtFloat ? 0 : 1];
        if (precision != P::EpqNone) {
            return;
        }
    }

    if (essl_) {
        if (basic == B::EbtSampler) {
            precision = SpEsslSamplerPrecision(type.sampler_);
        } else if (stage_ != IrShaderStage::EShLangFragment || basic == B::EbtAtomicUint) {
            precision = P::EpqHigh;
        } else if (basic != B::EbtFloat) {
            precision = P::EpqMedium;
        }
    } else {
        precision = P::EpqHigh;
    }
}

}

/**
 * @file sp-sampler-shape.h
 * @brief Computes dimensions shared by sampling, image and query overloads.
 */

#ifndef GLSL_SP_SAMPLER_SHAPE_H
#define GLSL_SP_SAMPLER_SHAPE_H

#include "../ast/ir-sampler.h"

namespace GLSL {

/**
 * @brief Returns spatial coordinate width with no array layer.
 * @param dimension Texture or storage image dimension.
 * @return Spatial width, or zero for an opaque type without ordinary coordinates.
 */
constexpr unsigned SpSpatialWidth(IrSamplerDim dimension) noexcept {
    using D = IrSamplerDim;
    switch (dimension) {
    case D::Esd1D:
    case D::EsdBuffer: return 1;
    case D::Esd2D:
    case D::EsdRect:   return 2;
    case D::Esd3D:
    case D::EsdCube:   return 3;
    default:           return 0;
    }
}

/**
 * @brief Counts the axes reported by an image or texture size query.
 * @param sampler Opaque resource descriptor.
 * @return Width of the signed-integer query result.
 */
constexpr unsigned SpSizeWidth(const IrSampler& sampler) noexcept {
    return SpSpatialWidth(sampler.dim_) + sampler.arrayed_ -
           (sampler.dim_ == IrSamplerDim::EsdCube);
}

}

#endif

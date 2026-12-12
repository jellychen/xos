/**
 * @file ir-qualifier.h
 * @brief Retains storage, interpolation, precision, memory and layout qualifiers.
 */

#ifndef GLSL_IR_QUALIFIER_H
#define GLSL_IR_QUALIFIER_H

#include "ir-semantic-kind.h"
#include "ir-fragment-depth.h"

namespace GLSL {

/**
 * @brief SPIR-V decoration payload defined in ir-spirv.h.
 */
struct IrSpirvDecorate;

/**
 * @brief Complete per-type qualifier data from glslang 16.0.0 TQualifier.
 */
struct IrQualifier {
    /**
     * @brief Optional source-language semantic name; absence differs from an empty name.
     */
    const char* semantic_name_ = nullptr;

    /**
     * @brief Storage class or parameter direction.
     */
    IrStorageQualifier storage_ = IrStorageQualifier::EvqTemporary;

    /**
     * @brief Resolved built-in variable identity.
     */
    IrBuiltInVariable built_in_ = IrBuiltInVariable::EbvNone;

    /**
     * @brief Originally declared built-in identity before semantic rewriting.
     */
    IrBuiltInVariable declared_built_in_ = IrBuiltInVariable::EbvNone;

    /**
     * @brief Declared result precision; EpqNone leaves precision unspecified.
     */
    IrPrecisionQualifier precision_ = IrPrecisionQualifier::EpqNone;

    /**
     * @brief require canonical treatment for cross-shader invariance.
     */
    bool invariant_ = false;

    /**
     * @brief Requests centroid interpolation.
     */
    bool centroid_ = false;

    /**
     * @brief Requests perspective-correct smooth interpolation.
     */
    bool smooth_ = false;

    /**
     * @brief Requests flat interpolation.
     */
    bool flat_ = false;

    /**
     * @brief Distinguishes specialization constants from frontend constants.
     */
    bool spec_constant_ = false;

    /**
     * @brief Marks nonuniform resource indexing or values.
     */
    bool non_uniform_ = false;

    /**
     * @brief Records an explicitly declared offset rather than an inferred offset.
     */
    bool explicit_offset_ = false;

    /**
     * @brief default blocks with matching names have structures merged when linking.
     */
    bool default_block_ = false;

    /**
     * @brief prevent contraction and reassociation, e.g., for 'precise' keyword, and expressions it
     * affects.
     */
    bool no_contraction_ = false;

    /**
     * @brief Requests interpolation without perspective correction.
     */
    bool nopersp_ = false;

    /**
     * @brief Requests explicitly controlled interpolation.
     */
    bool explicit_interp_ = false;

    /**
     * @brief Enables NV per-vertex interpolation.
     */
    bool pervertex_nv_ = false;

    /**
     * @brief Enables EXT per-vertex interpolation.
     */
    bool pervertex_ext_ = false;

    /**
     * @brief Marks per-primitive interface data.
     */
    bool per_primitive_nv_ = false;

    /**
     * @brief Marks per-view interface data.
     */
    bool per_view_nv_ = false;

    /**
     * @brief Marks per-task interface data.
     */
    bool per_task_nv_ = false;

    /**
     * @brief Marks per-patch tessellation data.
     */
    bool patch_ = false;

    /**
     * @brief Requests per-sample interpolation.
     */
    bool sample_ = false;

    /**
     * @brief Declares restricted aliasing.
     */
    bool restrict_ = false;

    /**
     * @brief Restricts memory access to reads.
     */
    bool readonly_ = false;

    /**
     * @brief Restricts memory access to writes.
     */
    bool writeonly_ = false;

    /**
     * @brief Requires coherent memory access.
     */
    bool coherent_ = false;

    /**
     * @brief Requires volatile memory access.
     */
    bool volatil_ = false;

    /**
     * @brief Marks access without temporal locality.
     */
    bool nontemporal_ = false;

    /**
     * @brief Requires device-scope coherence.
     */
    bool devicecoherent_ = false;

    /**
     * @brief Requires queue-family-scope coherence.
     */
    bool queuefamilycoherent_ = false;

    /**
     * @brief Requires workgroup-scope coherence.
     */
    bool workgroupcoherent_ = false;

    /**
     * @brief Requires subgroup-scope coherence.
     */
    bool subgroupcoherent_ = false;

    /**
     * @brief Requires shader-call-scope coherence.
     */
    bool shadercallcoherent_ = false;

    /**
     * @brief Marks memory access as nonprivate.
     */
    bool nonprivate_ = false;

    /**
     * @brief Initializes the declared object to the null value of its type.
     */
    bool null_init_ = false;

    /**
     * @brief Passes a SPIR-V intrinsic operand by reference.
     */
    bool spirv_by_reference_ = false;

    /**
     * @brief Emits a SPIR-V intrinsic operand as a literal.
     */
    bool spirv_literal_ = false;

    // Keep the three attachment flags before the aligned layout enums.

    /**
     * @brief Allows a non-coherent read of the current color attachment.
     */
    bool non_coherent_color_attachment_read_ = false;

    /**
     * @brief Allows a non-coherent read of the current depth attachment.
     */
    bool non_coherent_depth_attachment_read_ = false;

    /**
     * @brief Allows a non-coherent read of the current stencil attachment.
     */
    bool non_coherent_stencil_attachment_read_ = false;

    /**
     * @brief Matrix storage order; ElmNone means unspecified.
     */
    IrLayoutMatrix layout_matrix_ = IrLayoutMatrix::ElmNone;

    /**
     * @brief Block packing policy; ElpNone means unspecified.
     */
    IrLayoutPacking layout_packing_ = IrLayoutPacking::ElpNone;

    /**
     * @brief Declared byte offset; -1 means unspecified.
     */
    int layout_offset_ = -1;

    /**
     * @brief Declared byte alignment; -1 means unspecified.
     */
    int layout_align_ = -1;

    /**
     * @brief Interface location; 0xFFF means unspecified.
     */
    unsigned int layout_location_ = 0xFFF;

    /**
     * @brief Interface component; 4 means unspecified.
     */
    unsigned int layout_component_ = 4;

    /**
     * @brief Descriptor set; 0x3F means unspecified.
     */
    unsigned int layout_set_ = 0x3F;

    /**
     * @brief Resource binding; 0xFFFF means unspecified.
     */
    unsigned int layout_binding_ = 0xFFFF;

    /**
     * @brief Dual-source output index; 0xFF means unspecified.
     */
    unsigned int layout_index_ = 0xFF;

    /**
     * @brief Geometry stream; 0xFF means unspecified.
     */
    unsigned int layout_stream_ = 0xFF;

    /**
     * @brief Transform-feedback buffer; 0xF means unspecified.
     */
    unsigned int layout_xfb_buffer_ = 0xF;

    /**
     * @brief Transform-feedback byte stride; 0x3FFF means unspecified.
     */
    unsigned int layout_xfb_stride_ = 0x3FFF;

    /**
     * @brief Transform-feedback byte offset; 0x1FFF means unspecified.
     */
    unsigned int layout_xfb_offset_ = 0x1FFF;

    /**
     * @brief for input_attachment_index.
     */
    unsigned int layout_attachment_ = 0XFF;

    /**
     * @brief Specialization constant ID; 0x7FF means unspecified.
     */
    unsigned int layout_spec_constant_id_ = 0x7FF;

    /**
     * @brief Buffer reference alignment stored as log2(bytes); 0x3F means unspecified.
     */
    unsigned int layout_buffer_reference_align_ = 0x3F;

    /**
     * @brief Image format; ElfNone means unspecified.
     */
    IrLayoutFormat layout_format_ = IrLayoutFormat::ElfNone;

    /**
     * @brief Marks a push-constant block.
     */
    bool layout_push_constant_ = false;

    /**
     * @brief Marks a physical buffer reference.
     */
    bool layout_buffer_reference_ = false;

    /**
     * @brief Marks a geometry passthrough declaration.
     */
    bool layout_passthrough_ = false;

    /**
     * @brief Enables viewport-relative layer indexing.
     */
    bool layout_viewport_relative_ = false;

    /**
     * @brief Secondary viewport relative offset; -2048 means unspecified.
     */
    int layout_secondary_viewport_relative_offset_ = -2048;

    /**
     * @brief Marks a shader record block.
     */
    bool layout_shader_record_ = false;

    /**
     * @brief Requires complete fragment quads.
     */
    bool layout_full_quads_ = false;

    /**
     * @brief Enables quad derivative semantics.
     */
    bool layout_quad_deriv_ = false;

    /**
     * @brief Marks an NV hit-object shader record.
     */
    bool layout_hit_object_shader_record_nv_ = false;

    /**
     * @brief Explicit SPIR-V storage class; -1 means unspecified.
     */
    int spirv_storage_class_ = -1;

    /**
     * @brief Borrowed complete SPIR-V decoration graph; null when absent.
     */
    IrSpirvDecorate* spirv_decorate_ = nullptr;

    /**
     * @brief Enables bindless sampler access.
     */
    bool layout_bindless_sampler_ = false;

    /**
     * @brief Enables bindless image access.
     */
    bool layout_bindless_image_ = false;

    /**
     * @brief Marks a QCOM tile attachment layout.
     */
    bool layout_tile_attachment_qcom_ = false;

    /**
     * @brief Changes the origin of gl_FragCoord to the upper-left corner.
     */
    bool origin_upper_left_ = false;

    /**
     * @brief Places the centers of fragment pixels at integer coordinates.
     */
    bool pixel_center_integer_ = false;

    /**
     * @brief Uses the shader's sample mask in place of the rasterizer's coverage mask.
     */
    bool layout_override_coverage_ = false;

    /**
     * @brief Depth constraint specified by a gl_FragDepth redeclaration.
     */
    IrFragmentDepth fragment_depth_ = IrFragmentDepth::UNSPECIFIED;

    /**
     * @brief Face-specific stencil constraint on gl_FragStencilRefARB writes.
     */
    IrLayoutStencil fragment_stencil_ = IrLayoutStencil::ElsNone;
};

}  // namespace GLSL

#endif

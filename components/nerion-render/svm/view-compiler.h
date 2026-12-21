/**
 * @file view-compiler.h
 * @brief Track ray-dependent expressions independently from UV texture bindings.
 */

#ifndef NXR_NERION_RENDER_SVM_VIEW_COMPILER_H
#define NXR_NERION_RENDER_SVM_VIEW_COMPILER_H

#include "compiler.h"
#include "closure-branch.h"
#include "nodes/inputs.h"
#include "view-response.h"

#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>

namespace XOS::Nerion::Detail {

struct CompiledGraph;

/**
 * @brief Lower view-dependent edges into compact material parameters.
 * @details Construct once per graph compilation. Each key includes the source socket
 * so both Layer Weight outputs may feed different inputs of the same closure.
 */
class ViewCompiler final {
public:

    /**
     * @brief Emit primary UV coordinates for an analytic height expression.
     * @param index Dense UV Map node in the current graph.
     * @throws std::domain_error When virtual operand space is exhausted.
     */
    void PrimaryUv(std::size_t index);

    /**
     * @brief Recognize ray-dependent sources and affine color mappings.
     * @param index Dense index of the current instruction.
     * @param inputs Frozen node and previously evaluated operands.
     * @param forward True for the forward material where distance compensation is disabled.
     * @param graph Frozen attribute and layer names shared by both compiler passes.
     * @return True when evaluation must be deferred to the shading point.
     * @throws std::domain_error For unsupported ray-dependent expressions.
     */
    bool Lower(std::size_t index, const Inputs& inputs, bool forward, const CompiledGraph& graph);

    /**
     * @brief Extract ray-dependent inputs and replace them by neutral multipliers.
     * @param node Local copy of a closure declaration.
     * @return Shared response data or null for ordinary material bindings.
     * @throws std::domain_error For an unsupported destination.
     */
    [[nodiscard]] std::shared_ptr<const ViewResponse> Bind(ShaderNode& node);

    /**
     * @brief Merge compatible scattering channels before emitting register programs.
     * @param inputs Add Shader or Mix Shader and its preceding material operands.
     * @param dynamic Whether a factor varies with the surface point or ray.
     * @return Merged closure or null for a spatial mask to bake.
     * @throws std::domain_error For unsupported opacity or factor bindings.
     */
    [[nodiscard]] std::shared_ptr<MeshStandardMaterial> Layer(const Inputs& inputs, bool dynamic);

    /**
     * @brief Allocate physical registers for final channels of the output surface only.
     * @param surface Final closure owned by this compilation.
     * @throws std::domain_error For executable expressions beyond device limits.
     */
    void Publish(MeshStandardMaterial& surface);

    /**
     * @brief Check if a source has a deferred value in either representation.
     * @param link Source node and socket.
     * @return True for dynamic values and compact bindings.
     */
    [[nodiscard]] bool Deferred(const ShaderLink& link) const;

    /**
     * @brief Lower a scalar expression used exclusively by closure weights.
     * @param index Dense output index.
     * @param inputs Scalar node with resolved upstream signals.
     * @param fields Spatial operands baked independently of the incoming ray.
     * @throws std::domain_error For unsupported numeric expressions.
     */
    void LowerWeight(
        std::size_t                                                 index,
        const Inputs&                                               inputs,
        const std::map<ShaderLink, std::shared_ptr<const Texture>>& fields);

    /**
     * @brief Extract the spatial part of a texture multiplied by a per-hit factor.
     * @param factor Original socket driving Mix Shader.
     * @return Spatial source if the input was split, otherwise the original link.
     */
    [[nodiscard]] const ShaderLink& MaskSource(const ShaderLink& factor) const noexcept {
        const auto entry = textures_.find(factor);
        return entry == textures_.end() ? factor : entry->second;
    }

    /**
     * @brief Register a baked mask when the two branches require distinct BSDFs.
     * @param inputs Current spatial mix with two resolved material operands.
     * @param mask Immutable texture used as the scalar weight.
     * @return Layered result or a native texture blend for identical scattering laws.
     * @throws std::domain_error For unsupported masking or excessive program size.
     */
    [[nodiscard]] std::shared_ptr<MeshStandardMaterial> SpatialLayer(
        const Inputs&                         inputs,
        const std::shared_ptr<const Texture>& mask);

private:

    /**
     * @brief Emit all named sockets with one shared source binding.
     * @param index Dense node index.
     * @param inputs Requested attribute and domain.
     * @param graph Graph-local attribute table.
     * @param forward Use the raster scalar conversion.
     * @throws std::domain_error If the binding cannot be represented.
     */
    void
    Attribute(std::size_t index, const Inputs& inputs, const CompiledGraph& graph, bool forward);

    /**
     * @brief Lower a space conversion into scalar operations with draw-time coefficients.
     * @param index Frozen destination node.
     * @param inputs Linked or constant input vector and validated properties.
     * @param forward Select direction-based normals for the raster material.
     * @throws std::domain_error If the input cannot be represented by live expressions.
     */
    void VectorTransform(std::size_t index, const Inputs& inputs, bool forward);

    /**
     * @brief Apply a draw-time transform to three existing program operands.
     * @param vector Input components, including any folded literals.
     * @param from Validated source space.
     * @param to Validated destination space.
     * @param type POINT, VECTOR or NORMAL.
     * @param forward Use direction-based normals in the forward variant.
     * @return Transformed scalar operands in axis order.
     * @throws std::domain_error If the program exceeds the virtual address limit.
     */
    [[nodiscard]] SvmChannels Transform(
        SvmChannels      vector,
        std::string_view from,
        std::string_view to,
        std::string_view type,
        bool             forward);

    /**
     * @brief Multiply three live operands by a bound affine matrix.
     * @param vector Source in XYZ order.
     * @param matrix Symbolic matrix slot.
     * @param transpose Transpose only the linear part for normal transformations.
     * @param point Include translation for positional inputs.
     * @return Three transformed lanes.
     * @throws std::domain_error For exhausted virtual operands.
     */
    [[nodiscard]] SvmChannels
    ApplyMatrix(const SvmChannels& vector, ObjectField matrix, bool transpose, bool point);

    /**
     * @brief Compile the radial or UV variant of a tangent input.
     * @param inputs Validated direction, axis and UV name.
     * @param forward Use raster tangent conventions.
     * @param uvLayers Nonempty UV names in the graph's binding order.
     * @return Direction in world coordinates.
     * @throws std::domain_error For exhausted virtual operands.
     */
    [[nodiscard]] SvmChannels
    Tangent(const Inputs& inputs, bool forward, std::span<const std::string> uvLayers);

    /**
     * @brief Resolve a three-channel offset against the UV frame or object axes.
     * @param inputs Color, scale, neutral value and coordinate selector.
     * @param midlevel Shared neutral sample.
     * @param scale Distance per unit of signed displacement.
     * @param forward Select interpolated raster normalization.
     * @return World-space offset operands.
     * @throws std::domain_error If a link cannot be evaluated at a shading point.
     */
    [[nodiscard]] SvmChannels
    VectorDisplacement(const Inputs& inputs, SvmValue midlevel, SvmValue scale, bool forward);

    /**
     * @brief Lower the signed offset along a custom or implicit normal.
     * @param inputs Height node with resolved normal and space selection.
     * @param distance Signed distance after neutral level and scale.
     * @param forward Use forward normal conventions when true.
     * @return Three world-space offset operands.
     * @throws std::domain_error If the normal source cannot be evaluated.
     */
    [[nodiscard]] SvmChannels Displacement(const Inputs& inputs, SvmValue distance, bool forward);

    /**
     * @brief Defer a pair of distinct lobes until the output is published.
     * @param left First borrowed input surface.
     * @param right Second borrowed input surface.
     * @param mix Select complementary weights instead of addition.
     * @param weight Saturated second-branch weight.
     * @return Temporary result retained by the operand table.
     * @throws std::domain_error For independent per-lobe coverage.
     */
    [[nodiscard]] std::shared_ptr<MeshStandardMaterial> Branch(
        const MeshStandardMaterial& left,
        const MeshStandardMaterial& right,
        bool                        mix,
        SvmValue                    weight);

    /**
     * @brief Finish the surviving material channel programs on one leaf.
     * @param surface Standalone closure with virtual terminal references.
     * @param standalone Whether the surface is independent of a closure table.
     * @throws std::domain_error When a program exceeds a device limit.
     */
    void FinishLeaf(MeshStandardMaterial& surface, bool standalone) const;

    /**
     * @brief Deferred mix edges, branch identities and shared UV masks.
     */
    std::vector<ClosureBranch>                  branches_;
    std::set<const MeshStandardMaterial*>       layered_;
    std::vector<std::shared_ptr<const Texture>> masks_;

    /**
     * @brief Signals requiring a closure mask table even on a shared diffuse surface.
     */
    std::set<ShaderNodeId> masked_weights_;

    /**
     * @brief Intern one scalar texture and emit its dynamic read.
     * @param mask Immutable scalar image in the graph's UV frame.
     * @return Virtual operand shared across all expressions that read this field.
     */
    [[nodiscard]] SvmValue Mask(const std::shared_ptr<const Texture>& mask);

    /**
     * @brief Materialize a compact source only when consumed by another operation.
     * @param link Previously lowered output.
     * @return Three component expressions sharing virtual producers.
     * @throws std::domain_error For a normal or spatial binding unavailable to the program.
     */
    [[nodiscard]] SvmChannels Read(const ShaderLink& link);

    /**
     * @brief Recover a closure multiplier or a numeric source for further operations.
     * @param term Binding with any program reference still in virtual coordinates.
     * @return Per-channel expressions without an intermediate return.
     * @throws std::domain_error For unsupported shading frames.
     */
    [[nodiscard]] SvmChannels Expand(const ViewResponse::Term& term);

    /**
     * @brief Convert a signal to a scalar using its socket domain.
     * @param link Dynamic producer and socket.
     * @return Scalar expression in scene-linear units.
     * @throws std::domain_error For an unsupported producer.
     */
    [[nodiscard]] SvmValue Scalar(const ShaderLink& link);

    /**
     * @brief Project an authored normal onto the direction toward the previous vertex.
     * @param axis World-space components of the supplied normal.
     * @return Absolute cosine used by Fresnel and Layer Weight.
     * @throws std::domain_error For a program exceeding the virtual address limit.
     */
    [[nodiscard]] SvmValue ProjectNormal(const SvmChannels& axis);

    /**
     * @brief Lower a numeric operator to shared component expressions.
     * @param index Dense output index.
     * @param inputs Current node and all prior uniforms.
     * @param fields Scalar input expressions that include a sampled UV field.
     * @return True for a supported operator.
     * @throws std::domain_error For unsupported dynamic settings.
     */
    [[nodiscard]] bool Numeric(
        std::size_t                           index,
        const Inputs&                         inputs,
        const std::map<ShaderLink, SvmValue>& fields = {});

    /**
     * @brief Compile a ramp as shared piecewise interpolation weights.
     * @param index Dense ramp index.
     * @param inputs Ramp configuration and uniform values.
     * @param factor Dynamic position.
     * @throws std::domain_error For an invalid program.
     */
    void Ramp(std::size_t index, const Inputs& inputs, SvmValue factor);

    /**
     * @brief Lowered numeric components indexed by the full output identity.
     */
    std::map<ShaderLink, SvmChannels> values_;

    /**
     * @brief Delay selection of Light Path instructions until a socket is consumed.
     */
    std::set<ShaderNodeId> paths_;

    /**
     * @brief Cache implicit color and vector conversions across consumers.
     */
    std::map<ShaderLink, SvmValue> scalars_;

    /**
     * @brief Fold a fixed color interpolation into a response term.
     * @param index Dense output index.
     * @param inputs Mix or ramp with a ray-dependent factor.
     * @param term Previously compiled expression.
     * @throws std::domain_error If the mapping is nonlinear or texture-dependent.
     */
    void Remap(std::size_t index, const Inputs& inputs, ViewResponse::Term term);

    /**
     * @brief Sparse ray-dependent outputs in topological order, empty for conventional graphs.
     */
    std::map<ShaderLink, ViewResponse::Term> terms_;

    /**
     * @brief Virtual expressions awaiting the final material channel selection.
     */
    SvmCompiler compiler_;

    /**
     * @brief UV factors detached from a terminal product and restored on the closure.
     * @details The material's ordinary texture slot applies this factor after the ray gain.
     */
    std::map<ShaderLink, ShaderLink> textures_;

    /**
     * @brief Spatial strength links to bind as radiance maps before applying distance gain.
     */
    std::map<ShaderNodeId, ShaderLink> strengths_;
};

}

#endif

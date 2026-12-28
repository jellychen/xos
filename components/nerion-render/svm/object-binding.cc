/**
 * @file object-binding.cc
 * @brief Patch only the uniform operands retained by the material compiler.
 */

#include "object-binding.h"
#include "compiled-graph.h"
#include "closure-set.h"
#include "nodes/lattice.h"
#include "view-response.h"
#include "forward/closure-table.h"
#include "../scene/geometry.h"
#include "../scene/object-3d.h"
#include "../scene/scene.h"
#include "../renderable/instanced-mesh.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Derive a stable variation from the Blender object name and placement.
 * @param object Object whose name is shared by raster and path captures.
 * @param instance One-based placement or zero for a single object.
 * @return Unit interval sample, stable under scene reordering and camera movement.
 */
float Variation(const Object3D& object, std::size_t instance) noexcept {
    /*
     * Blender hashes the name bytes with radix 37 and uses a second word
     * of zero for ordinary objects. Unnamed scene nodes use their stable ID.
     */
    std::uint32_t key = object.name_.empty() ? static_cast<std::uint32_t>(object.Id()) : 0;
    for (const char byte : object.name_) {
        key = key * 37u + static_cast<std::uint32_t>(byte);
    }
    return float(Lattice<2>({key, static_cast<std::uint32_t>(instance)})) * 0x1p-32f;
}

/**
 * @brief Invert a placement once for all reverse transforms and path normals.
 * @param model Local-to-world affine transform.
 * @param forward Select the raster fallback when diagonal regularization also fails.
 * @return World-to-local transform, including the translated origin.
 */
Matrix InversePlacement(const Matrix& model, bool forward) noexcept {
    auto axes = glm::mat3{model};
    auto det  = glm::determinant(axes);
    if (det == 0.f) {
        /*
         * A collapsed scale can still leave a visible plane. Both pipelines
         * try a small diagonal perturbation before their last-resort inverse.
         */
        axes += glm::mat3{1.e-8f};
        det = glm::determinant(axes);
        if (det == 0.f) {
            if (forward) {
                return Matrix{1.f};
            }
            det = std::numeric_limits<float>::max();
        }
    }
    const auto inverse = glm::transpose(glm::mat3{
        glm::cross(axes[1], axes[2]) / det,
        glm::cross(axes[2], axes[0]) / det,
        glm::cross(axes[0], axes[1]) / det});
    Matrix     result{inverse};
    result[3] = glm::vec4{inverse * -glm::vec3{model[3]}, 1.f};
    return result;
}

/**
 * @brief Pack only the affine transforms requested by live program operands.
 * @param values Per-draw scalar bindings in row-major coefficient order.
 * @param fields Matrix demand across the parent surface and its leaves.
 * @param geometry Original mesh supplying the generated coordinate bounds, or null.
 * @param model Object-to-world transform after instancing.
 * @param view Right-handed world-to-view matrix before projection.
 * @param forward Select singular placement behavior for the current renderer.
 */
void BindTransforms(
    ObjectValues&   values,
    unsigned        fields,
    const Geometry* geometry,
    const Matrix&   model,
    const Matrix&   view,
    bool            forward) noexcept {
    const auto needs = [fields](ObjectField field) { return (fields & ObjectBit(field)) != 0; };
    const auto pack  = [&](ObjectField field, const Matrix& matrix) {
        const auto base = ObjectOffset(field);
        for (unsigned row = 0; row < 3; ++row) {
            for (unsigned column = 0; column < 4; ++column) {
                values[base + 4 * row + column] = matrix[column][row];
            }
        }
    };
    if (needs(ObjectField::MODEL)) {
        pack(ObjectField::MODEL, model);
    }
    const bool radial = needs(ObjectField::RADIAL_X) || needs(ObjectField::RADIAL_Y);
    Matrix     inverseModel;
    if (needs(ObjectField::INVERSE_MODEL) || needs(ObjectField::INVERSE_MODEL_VIEW) ||
        needs(ObjectField::UV_NORMAL) || (radial && !forward)) {
        inverseModel = InversePlacement(model, forward);
        if (needs(ObjectField::INVERSE_MODEL)) {
            pack(ObjectField::INVERSE_MODEL, inverseModel);
        }
    }
    if (needs(ObjectField::UV_NORMAL)) {
        /*
         * The shared attribute already includes the placement's linear part.
         * Undo it before applying the inverse transpose to the UV tangent.
         */
        const auto reverse = glm::mat3{inverseModel};
        pack(ObjectField::UV_NORMAL, Matrix{glm::transpose(reverse) * reverse});
    }
    if ((radial || needs(ObjectField::GENERATED)) && geometry && geometry->LocalBounds()) {
        /*
         * Fold the generated-coordinate box, selected radial swizzle and
         * final direction transform into one affine map per requested axis.
         * A collapsed dimension stays at the midpoint of the box.
         */
        const auto&     box        = *geometry->LocalBounds();
        const auto      reciprocal = [](float extent) { return extent > 0 ? 1.f / extent : 0.f; };
        const glm::vec3 center{box.center_.x_, box.center_.y_, box.center_.z_};
        const glm::vec3 scale{
            reciprocal(box.maximum_.x_ - box.minimum_.x_),
            reciprocal(box.maximum_.y_ - box.minimum_.y_),
            reciprocal(box.maximum_.z_ - box.minimum_.z_)};
        if (needs(ObjectField::GENERATED)) {
            /*
             * Generated coordinates depend only on the rest mesh, so instances
             * and later skinning poses can share the same six scalar operands.
             */
            const auto offset = ObjectOffset(ObjectField::GENERATED);
            for (unsigned axis = 0; axis < 3; ++axis) {
                /*
                 * Automatic texture space has a minimum nonzero half-extent
                 * of 1e-5. A flat axis retains zero scale and maps to 0.5.
                 */
                const auto gain               = std::min(scale[axis], 50000.f);
                values[offset + 2 * axis]     = gain;
                values[offset + 2 * axis + 1] = 0.5f - gain * center[axis];
            }
        }
        const auto bind = [&](ObjectField field, unsigned axis) {
            glm::mat3 rotation{0.f};
            rotation[2][axis] = -scale.z;
            rotation[axis][2] = scale[axis];
            const auto basis = forward ? glm::mat3{model} : glm::transpose(glm::mat3{inverseModel});
            const auto linear = basis * rotation;
            Matrix     frame{linear};
            frame[3] = glm::vec4{linear * -center, 1.f};
            pack(field, frame);
        };
        if (needs(ObjectField::RADIAL_X)) {
            bind(ObjectField::RADIAL_X, 1);
        }
        if (needs(ObjectField::RADIAL_Y)) {
            bind(ObjectField::RADIAL_Y, 0);
        }
    }
    if (!needs(ObjectField::VIEW) && !needs(ObjectField::INVERSE_VIEW) &&
        !needs(ObjectField::MODEL_VIEW) && !needs(ObjectField::INVERSE_MODEL_VIEW)) {
        return;
    }

    /*
     * Shading coordinates use positive Z in front of the camera. Reflect
     * the entire third row, including translation, once per active binding.
     * The camera basis remains orthonormal, so the inverse is a transpose.
     */
    auto camera = view;
    for (unsigned column = 0; column < 4; ++column) {
        camera[column].z = -camera[column].z;
    }
    if (needs(ObjectField::VIEW)) {
        pack(ObjectField::VIEW, camera);
    }
    if (needs(ObjectField::MODEL_VIEW)) {
        pack(ObjectField::MODEL_VIEW, camera * model);
    }
    if (needs(ObjectField::INVERSE_VIEW) || needs(ObjectField::INVERSE_MODEL_VIEW)) {
        const auto axes = glm::transpose(glm::mat3{camera});
        Matrix     inverseView{axes};
        inverseView[3] = glm::vec4{axes * -glm::vec3{camera[3]}, 1.f};
        if (needs(ObjectField::INVERSE_VIEW)) {
            pack(ObjectField::INVERSE_VIEW, inverseView);
        }
        if (needs(ObjectField::INVERSE_MODEL_VIEW)) {
            pack(ObjectField::INVERSE_MODEL_VIEW, inverseModel * inverseView);
        }
    }
}

/**
 * @brief Visit the channel programs without inspecting the authored graph.
 * @param surface Optional shading parameters of the main surface or a leaf.
 * @return Fields used in any active channel.
 */
unsigned ChannelFields(const MeshStandardParameters* surface) noexcept {
    unsigned fields = 0;
    if (surface && surface->view_response_) {
        if (const auto& normal = surface->view_response_->normal_program_) {
            fields |= normal->ObjectFields();
        }
        for (const auto& program : surface->view_response_->programs_) {
            if (program) {
                fields |= program->ObjectFields();
            }
        }
    }
    return fields;
}

/**
 * @brief Resolve one named numeric property on the submission thread.
 * @param object Authored node before projection.
 * @param instance One-based placement or zero for a regular mesh.
 * @param domain Source selected by the material.
 * @param name Exact property name.
 * @return Linear channels, transparent black for a missing property.
 */
glm::vec4 UniformAttribute(
    const Object3D&  object,
    std::size_t      instance,
    std::string_view domain,
    std::string_view name) {
    if (domain == "VIEW_LAYER") {
        /*
         * Only the nearest Scene supplies view defaults. Parent groups
         * never shadow them with their own object properties.
         */
        for (auto* parent = object.Parent(); parent; parent = parent->Parent()) {
            if (const auto* scene = dynamic_cast<const Scene*>(parent)) {
                return scene->attributes_.Get(name).value_or(glm::vec4{});
            }
        }
        return {};
    }
    if (instance && domain == "INSTANCER") {
        if (const auto* mesh = dynamic_cast<const InstancedMesh*>(&object)) {
            if (const auto* props = mesh->FindAttributesAt(instance - 1)) {
                if (const auto value = props->Get(name)) {
                    return *value;
                }
            }
        }
    }
    if (name == "color") {
        const auto& c = object.object_color_;
        return {c.r_, c.g_, c.b_, c.a_};
    }
    if (name == "pass_index") {
        return {glm::vec3{float(object.pass_index_)}, 1.f};
    }
    if (name == "location" || name == "scale") {
        const auto& v = name == "location" ? object.position_ : object.scale_;
        return {v.x_, v.y_, v.z_, 1.f};
    }
    return object.attributes_.Get(name).value_or(glm::vec4{});
}

/**
 * @brief Resolve each shared domain and name once for the selected draw.
 * @param slots Packed attribute table with six components per request.
 * @param graph Compiled source of names.
 * @param object Scene node that owns the surface.
 * @param geometry Geometry snapshot or null for a non-mesh draw.
 * @param instance One-based placement index.
 * @param forward True for raster UV lookup.
 */
void BindAttributes(
    std::span<float>     slots,
    const CompiledGraph& graph,
    const Object3D&      object,
    const Geometry*      geometry,
    std::size_t          instance,
    bool                 forward) {
    for (const auto& [domain, name] : graph.attributes_) {
        auto dst = slots.first<kAttributeStride>();
        slots    = slots.subspan(kAttributeStride);
        if (domain != "GEOMETRY") {
            const auto v = UniformAttribute(object, instance, domain, name);
            for (unsigned lane = 0; lane < 4; ++lane) {
                dst[lane] = v[lane];
            }
            continue;
        }
        /*
         * Existing vertex selectors encode color, primary UV and zero.
         * A missing geometric value retains alpha one. The UV alias is
         * engine dependent even when the mesh has an explicitly named map.
         */
        const bool uv    = geometry && (name == geometry->UvLayerName() ||
                                     (forward ? name.empty() : name == "uv"));
        const bool color = geometry && !name.empty() && name == geometry->ColorLayerName();
        constexpr std::array<float, kAttributeStride> kUv{25, 26, 15, 15, 1, 1};
        constexpr std::array<float, kAttributeStride> kColor{21, 22, 23, 24, 0, 0};
        constexpr std::array<float, kAttributeStride> kMissing{15, 15, 15, 15, 1, 0};
        std::ranges::copy(uv ? kUv : color ? kColor : kMissing, dst.begin());
    }
}

/**
 * @brief Copy the channels that need object values while sharing all other programs.
 * @param surface Destination in a private draw.
 * @param values Resolved placement inputs.
 * @param attributes Uniform properties and vertex selectors.
 * @param forward Whether the camera needs a standalone instruction image.
 */
void BindChannels(
    MeshStandardParameters* surface,
    const ObjectValues&     values,
    std::span<const float>  attributes,
    [[maybe_unused]] bool   forward) {
    if (!ChannelFields(surface)) {
        return;
    }
    auto response = std::make_shared<ViewResponse>(*surface->view_response_);
    if (auto& normal = response->normal_program_; normal && normal->ObjectFields()) {
        normal = normal->BindObject(values, attributes);
    }
    for (auto& program : response->programs_) {
        if (program && program->ObjectFields()) {
            program = program->BindObject(values, attributes);
        }
    }
#if defined(NXR_RENDER_HAS_D3D12) || defined(NXR_RENDER_HAS_VULKAN) || defined(NXR_RENDER_HAS_GLES)
    if (forward) {
        std::vector<glm::vec4> rows(response->TraceRows());
        response->PackTrace(rows);
        response->forward_image_ = ForwardProgramImage(rows);
    }
#endif
    surface->view_response_ = std::move(response);
}

}  // namespace

/**
 * @brief Aggregate per-object requirements for all leaves and weights.
 * @param material Compiled material, including a possible closure list.
 * @return Bit mask of live scalar inputs.
 */
unsigned ObjectFields(const MeshMaterial& material) noexcept {
    const auto* surface = material.Standard();
    unsigned    fields  = ChannelFields(surface);
    if (surface && surface->closures_) {
        for (const auto& leaf : surface->closures_->leaves_) {
            fields |= ChannelFields(leaf.material_.Standard());
            if (leaf.program_) {
                fields |= leaf.program_->ObjectFields();
            }
        }
    }
    return fields;
}

/**
 * @brief Read only the inputs used by the selected shading variant.
 * @param material Material to record.
 * @param forward True for the raster variant, false for path tracing.
 * @return Precomputed mask or zero without an authored program.
 */
unsigned ObjectDemand(const MeshMaterial& material, bool forward) noexcept {
    const auto& graph = material.shader_program_;
    if (!graph) {
        return 0;
    }
    return forward ? graph->forward_object_fields_ : graph->object_fields_;
}

/**
 * @brief Specialize an immutable draw for the current object and placement.
 * @param material Private copy of the selected shading variant.
 * @param object Source of display color, stable identity and pass index.
 * @param geometry Borrowed mesh for generated coordinates and named UVs, or null without a mesh.
 * @param model Local-to-world transform.
 * @param view Right-handed world-to-view matrix before projection.
 * @param instance One-based placement index, zero for a single object.
 * @param forward Whether to build standalone raster program storage.
 * @param occlusionDistance Inherited path radius captured from the current scene.
 */
void BindObject(
    MeshMaterial&   material,
    const Object3D& object,
    const Geometry* geometry,
    const Matrix&   model,
    const Matrix&   view,
    std::size_t     instance,
    bool            forward,
    float           occlusionDistance) {
    auto* surface = material.Standard();
    if (!surface) {
        return;
    }
    const auto color  = object.object_color_;
    const auto fields = ObjectDemand(material, forward);
    const auto random =
        (fields & ObjectBit(ObjectField::RANDOM)) ? Variation(object, instance) : 0.f;
    ObjectValues values{
        model[3].x,
        model[3].y,
        model[3].z,
        color.r_,
        color.g_,
        color.b_,
        color.a_,
        float(object.pass_index_),
        float(material.pass_index_),
        random};
    values[ObjectOffset(ObjectField::OCCLUSION_DISTANCE)] =
        std::isfinite(occlusionDistance) ? std::max(occlusionDistance, 0.f) : 0.f;
    /*
     * Native tangent streams include the placement mirror. Remove it
     * before computing the bitangent in the original object frame.
     */
    if (fields & ObjectBit(ObjectField::ORIENTATION)) {
        values[ObjectOffset(ObjectField::ORIENTATION)] =
            glm::determinant(glm::mat3{model}) < 0.f ? -1.f : 1.f;
    }
    if ((fields & ObjectBit(ObjectField::UV_LAYER)) && geometry && material.shader_program_) {
        const auto& names = material.shader_program_->uv_layers_;
        const auto  match = std::ranges::find(names, geometry->UvLayerName());
        if (match != names.end()) {
            values[ObjectOffset(ObjectField::UV_LAYER)] = float(1 + (match - names.begin()));
        }
    }
    if (fields & (kModelFields | ObjectBit(ObjectField::VIEW) |
                  ObjectBit(ObjectField::INVERSE_VIEW) | ObjectBit(ObjectField::GENERATED))) {
        BindTransforms(values, fields, geometry, model, view, forward);
    }
    /*
     * Keep small attribute tables on the stack. No lookups or allocations
     * are needed when all named outputs were removed by liveness analysis.
     */
    std::array<float, 4 * kAttributeStride> local;
    std::vector<float>                      overflow;
    std::span<float>                        attributes;
    if (fields & (ObjectBit(ObjectField::ATTRIBUTE) | ObjectBit(ObjectField::INSTANCE_ATTRIBUTE))) {
        const auto& graph = *material.shader_program_;
        const auto  size  = graph.attributes_.size() * kAttributeStride;
        if (size > local.size()) {
            overflow.resize(size);
            attributes = overflow;
        } else {
            attributes = std::span{local}.first(size);
        }
        BindAttributes(attributes, graph, object, geometry, instance, forward);
    }
    BindChannels(surface, values, attributes, forward);
    if (!surface->closures_) {
        return;
    }

    /*
     * The forward texture cache belongs to this placement. A new closure
     * set keeps its once flag independent while retaining shared mask images.
     */
    auto bound                = std::make_shared<ClosureSet>();
    bound->leaves_            = surface->closures_->leaves_;
    bound->masks_             = surface->closures_->masks_;
    bound->depth_slot_        = surface->closures_->depth_slot_;
    bound->raycast_slot_      = surface->closures_->raycast_slot_;
    bound->static_mask_count_ = surface->closures_->static_mask_count_;
    bound->transmissive_      = surface->closures_->transmissive_;
    bound->holdout_           = surface->closures_->holdout_;
    bound->ray_portal_        = surface->closures_->ray_portal_;
    for (auto& leaf : bound->leaves_) {
        BindChannels(leaf.material_.Standard(), values, attributes, false);
        if (leaf.program_ && leaf.program_->ObjectFields()) {
            leaf.program_         = leaf.program_->BindObject(values, attributes);
            leaf.forward_program_ = leaf.program_;
        }
    }
    /*
     * Placement literals vary without changing the program. Keep the
     * authored register assignment even when two inputs happen to match.
     */
    if (forward) {
        bound->BindFragmentSignals(*surface->closures_, values, attributes);
    } else {
        bound->BindPathSignals(*surface->closures_, values, attributes);
    }
    surface->closures_ = std::move(bound);
}

}  // namespace XOS::Nerion::Detail

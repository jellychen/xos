/**
 * @file surface-program.cc
 * @brief Compose linear closure weights in the material instruction graph.
 */

#include "view-compiler.h"
#include "forward/closure-table.h"

#include <algorithm>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Check for a linear diffuse response with a common unperturbed frame.
 * @param surface Intermediate closure with neutral values for deferred bindings.
 * @return True when a weighted color exactly describes its diffuse scattering.
 */
bool IsLinearDiffuse(const MeshStandardMaterial& surface) noexcept {
    if (surface.normal_map_ || surface.bump_map_ || surface.opacity_ != 1.f) {
        return false;
    }
    if (surface.microfacet_ == MicrofacetModel::DIFFUSE) {
        return true;
    }

    /*
     * Retain the uniform diffuse subset of Principled. A deferred or
     * textured metalness can still turn its specular lobe back on.
     */
    const auto sheen = surface.sheen_color_;
    return surface.microfacet_ == MicrofacetModel::PRINCIPLED && surface.specular_intensity_ == 0 &&
           surface.metalness_ == 0 && !surface.metallic_roughness_map_ && !surface.view_response_ &&
           surface.transmission_ == 0 && surface.clearcoat_ == 0 && !surface.sheen_color_map_ &&
           sheen.r_ == 0 && sheen.g_ == 0 && sheen.b_ == 0;
}

/**
 * @brief Test for emission without an accompanying scattering lobe.
 * @param surface Candidate additive closure.
 * @return True when adding this material leaves the other BSDF unchanged.
 */
bool IsEmission(const MeshStandardMaterial& surface) noexcept {
    const auto color = surface.color_;
    return IsLinearDiffuse(surface) && color.r_ == 0 && color.g_ == 0 && color.b_ == 0;
}

}

/**
 * @brief Compose emission and compatible diffuse weights using virtual operands.
 * @param inputs Layer declaration and already lowered inputs.
 * @param dynamic Whether the factor varies with the surface point or ray.
 * @return A closure in the current graph or null to bake a spatial mask.
 * @throws std::domain_error For unsupported coverage or an invalid weight program.
 */
std::shared_ptr<MeshStandardMaterial> ViewCompiler::Layer(const Inputs& inputs, bool dynamic) {
    const auto& node    = inputs.node_;
    const auto& left    = inputs.Surface("first");
    const auto& right   = inputs.Surface("second");
    const bool  mix     = node.type_ == "mixSurface";
    const auto  source  = node.links_.find("factor");
    const bool  varying = mix && source != node.links_.end() && Deferred(source->second);
    /*
     * Preserve operand identity for shared subgraphs and constant endpoints.
     * An alias never creates another independent sampling choice.
     */
    const auto select = [&](const char* name) {
        return std::get<std::shared_ptr<MeshStandardMaterial>>(
            inputs.values_[node.links_.at(name).first]);
    };
    if (mix && &left == &right) {
        return select("first");
    }
    if (dynamic && !varying) {
        return {};
    }

    /*
     * A constant endpoint can omit an entire BSDF, including programs that
     * would be too large to execute if the other endpoint were also live.
     */
    SvmValue weight = 1.f;
    if (varying) {
        if (textures_.contains(source->second)) {
            return {};
        }
        weight = compiler_.Emit(SvmOp::ADD, Scalar(source->second), 0.f, 0.f, true);
        if (masked_weights_.contains(source->second.first)) {
            return Branch(left, right, true, weight);
        }
    } else if (mix) {
        const auto factor = std::clamp(inputs.Scalar("factor", 0.5f), 0.f, 1.f);
        if (factor == 0 || factor == 1) {
            return select(factor == 0 ? "first" : "second");
        }
        if (left.opacity_ == 0 || right.opacity_ == 0) {
            /*
             * Preserve the visible closure and its program on alpha hits.
             */
            const bool  clear   = left.opacity_ == 0;
            const auto& visible = clear ? right : left;
            auto        layer   = std::make_shared<MeshStandardMaterial>(visible);
            if (layered_.contains(&visible)) {
                /*
                 * Coverage belongs to the visibility test. Retain the same
                 * conditional BSDF without attenuating the surviving paths twice.
                 */
                const auto found = std::ranges::find(branches_, &visible, &ClosureBranch::output_);
                auto       edges = *found;
                edges.output_    = layer.get();
                branches_.push_back(edges);
                layered_.insert(layer.get());
            }
            layer->opacity_ *= clear ? factor : 1.f - factor;
            layer->transparent_ = true;
            return layer;
        }
        weight = factor;
    }

    if (layered_.contains(&left) || layered_.contains(&right) || left.ray_portal_ ||
        right.ray_portal_ || left.microfacet_ == MicrofacetModel::HOLDOUT ||
        right.microfacet_ == MicrofacetModel::HOLDOUT) {
        return Branch(left, right, mix, weight);
    }

    /*
     * Additive emission can accompany a non-diffuse BSDF. Leave that
     * closure's existing base, roughness and metalness programs intact.
     */
    const bool firstLight  = IsEmission(left);
    const bool secondLight = IsEmission(right);
    /*
     * Two diffuse inputs share a sampling slot but retain distinct colors.
     * Folding them would replace the selected lobe with its expectation.
     * Pure emission, on the other hand, never competes for the slot.
     */
    if (!firstLight && !secondLight) {
        return Branch(left, right, mix, weight);
    }
    const bool lambert   = left.diffuse_roughness_ == 0.f && right.diffuse_roughness_ == 0.f;
    const bool mergeBase = IsLinearDiffuse(left) && IsLinearDiffuse(right) && (lambert || !mix);

    /*
     * A uniform emission can be added to a perturbed BSDF. An angular
     * emitter needs its own unperturbed frame in that configuration.
     */
    const bool separateFrame = ((left.normal_map_ || left.bump_map_) && right.view_response_) ||
                               ((right.normal_map_ || right.bump_map_) && left.view_response_);
    if ((mix && !mergeBase) || left.opacity_ != 1.f || right.opacity_ != 1.f || separateFrame) {
        return Branch(left, right, mix, weight);
    }

    /*
     * A common sampler factors out of both weighted terms. A zero branch
     * imposes no sampler constraint. Distinct nonzero maps need two reads.
     */
    const auto emits = [](const MeshStandardMaterial& surface) {
        const auto color = surface.emissive_;
        return surface.emissive_intensity_ != 0.f &&
               (color.r_ != 0 || color.g_ != 0 || color.b_ != 0);
    };
    if (emits(left) && emits(right) && left.emissive_map_ != right.emissive_map_) {
        return Branch(left, right, mix, weight);
    }
    auto result           = std::make_shared<MeshStandardMaterial>(firstLight ? right : left);
    result->emissive_map_ = emits(left) ? left.emissive_map_ : right.emissive_map_;
    auto response =
        result->view_response_ ? std::make_shared<ViewResponse>(*result->view_response_) : nullptr;

    /*
     * Treat tint and strength as separate authoring inputs. The closure
     * consumes their product once, regardless of nesting or shared links.
     */
    const auto read = [&](const MeshStandardMaterial& surface, ViewResponse::Slot slot) {
        const bool      glow  = slot == ViewResponse::EMISSION;
        const auto      tint  = glow ? surface.emissive_ : surface.color_;
        const float     scale = glow ? surface.emissive_intensity_ : 1.f;
        const glm::vec3 color = scale * glm::vec3{tint.r_, tint.g_, tint.b_};
        SvmChannels     channels{color.x, color.y, color.z};
        const auto&     binding = surface.view_response_;
        if (binding && binding->Active(slot)) {
            const auto gain = Expand(binding->terms_[slot]);
            for (unsigned i = 0; i < 3; ++i) {
                if (color[i] == 1.f) {
                    channels[i] = gain[i];
                } else if (color[i] != 0.f) {
                    channels[i] = compiler_.Emit(SvmOp::MULTIPLY, gain[i], color[i]);
                }
            }
        }
        return channels;
    };

    /*
     * All channels and lobes share one complement of the clamped weight.
     */
    const SvmValue inverse = mix ? compiler_.Emit(SvmOp::SUBTRACT, 1.f, weight) : SvmValue{1.f};
    const auto     combine = [&](ViewResponse::Slot slot) -> Color {
        auto       a = read(left, slot);
        const auto b = read(right, slot);
        for (unsigned i = 0; i < 3; ++i) {
            if (!mix) {
                a[i] = compiler_.Emit(SvmOp::ADD, a[i], b[i]);
            } else if (a[i] != b[i]) {
                /*
                 * Weight the two branches separately so a bright first
                 * branch cannot erase the other endpoint by cancellation.
                 */
                const auto first = compiler_.Emit(SvmOp::MULTIPLY, inverse, a[i]);
                a[i]             = compiler_.Emit(SvmOp::MULTIPLY_ADD, weight, b[i], first);
            }
        }

        /*
         * A black emission or identical constant base should remain a
         * uniform. In particular it must not create a spurious mesh light.
         */
        if (!a[0].index() && !a[1].index() && !a[2].index()) {
            if (response) {
                response->terms_[slot] = {};
            }
            return {std::get<float>(a[0]), std::get<float>(a[1]), std::get<float>(a[2]), 1};
        }
        if (!response) {
            response = std::make_shared<ViewResponse>();
        }
        auto& term = response->terms_[slot];
        term       = {};
        term[0]    = {float(compiler_.Terminal(a)), 0, 0, ViewResponse::kProgram};
        return {1, 1, 1, 1};
    };

    if (mergeBase) {
        result->color_ = combine(ViewResponse::BASE);
    }
    result->emissive_           = combine(ViewResponse::EMISSION);
    result->emissive_intensity_ = 1.f;
    result->view_response_      = std::move(response);
    return result;
}

/**
 * @brief Allocate device programs only for surviving surface channels.
 * @param surface Compiled output, prior to publication to a mesh.
 * @param standalone Whether to provide a separate forward instruction image.
 * @throws std::domain_error For a program that exceeds execution limits.
 */
void ViewCompiler::FinishLeaf(MeshStandardMaterial& surface, [[maybe_unused]] bool standalone)
    const {
    if (!surface.view_response_) {
        return;
    }

    /*
     * Keep shared upstream bindings immutable. A compact angular binding
     * needs no program allocation, even when another branch used arithmetic.
     */
    std::shared_ptr<ViewResponse> material;
    if (const auto root = surface.view_response_->normal_root_) {
        material                  = std::make_shared<ViewResponse>(*surface.view_response_);
        material->normal_program_ = compiler_.Finish(*root);
        material->normal_root_.reset();
    }
    for (unsigned slot = 0; slot < ViewResponse::COUNT; ++slot) {
        const auto header = surface.view_response_->terms_[slot][0];
        if (header.w != ViewResponse::kProgram) {
            continue;
        }
        if (!material) {
            material = std::make_shared<ViewResponse>(*surface.view_response_);
        }
        material->programs_[slot] = compiler_.Finish(static_cast<unsigned>(header.x));
    }
    if (material) {
#if defined(NXR_RENDER_HAS_D3D12) || defined(NXR_RENDER_HAS_VULKAN) || defined(NXR_RENDER_HAS_GLES)
        if (standalone &&
            (!material->normal_program_ || !material->normal_program_->ObjectFields()) &&
            std::ranges::none_of(material->programs_, [](const auto& program) {
                return program && program->ObjectFields();
            })) {
            std::vector<glm::vec4> rows(material->TraceRows());
            material->PackTrace(rows);
            material->forward_image_ = ForwardProgramImage(rows);
        }
#endif
        surface.view_response_ = std::move(material);
    }
}

}

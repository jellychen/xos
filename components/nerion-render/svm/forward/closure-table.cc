/**
 * @file closure-table.cc
 * @brief Lower shader closures into the storage buffer consumed by forward fragments.
 */

#include "closure-table.h"
#include "../shared-signals.h"
#include "../closure-set.h"
#include "../opcode.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

using Source = std::shared_ptr<const Texture>;

/**
 * @brief Append one descriptor per UV view. Atlas lookups keep the original sampler semantics.
 * @param views Distinct texture views in first-use order.
 * @param atlas Images and their texel origins.
 * @param rows Destination shared by the frame.
 * @return Absolute descriptor offsets indexed by texture view, with null mapped to zero.
 */
std::unordered_map<const Texture*, float> PackViews(
    std::span<const Source>    views,
    const ForwardTextureAtlas& atlas,
    std::vector<glm::vec4>&    rows) {
    std::unordered_map<const Texture*, float> offsets{
        {nullptr, 0.f}
    };
    for (const auto& view : views) {
        const auto& source  = Texture::ImageSource(view);
        const auto  origin  = atlas.origins_.at(source.get());
        const auto& sampler = source->Sampling();
        const auto  flags   = unsigned(sampler.wrap_u_) | unsigned(sampler.wrap_v_) << 2 |
                           unsigned(sampler.minification_) << 4 |
                           unsigned(sampler.magnification_) << 5;
        const auto& m    = view->UvTransform();
        const auto  size = source->GetImage().size_;
        offsets.emplace(view.get(), float(rows.size()));
        rows.emplace_back(
            origin.x,
            view->Coordinates().channel_,
            flags,
            atlas.pages_[origin.x] == source ? 0 : 1);
        rows.emplace_back(m[0], m[1], m[2], size.width_);
        rows.emplace_back(m[4], m[5], m[6], size.height_);
        rows.emplace_back(origin.y, origin.z, 0, 0);
    }
    return offsets;
}

}

/**
 * @brief Store each little-endian float as four bytes for exact shader register decoding.
 * @param rows Program and parameter rows in shader order.
 * @return Linear texture with up to 1024 records per scanline.
 * @throws std::length_error If the image would exceed the portable dimensions.
 */
std::shared_ptr<const Texture> ForwardProgramImage(std::span<const glm::vec4> rows) {
    if (rows.empty() || rows.size() > (1u << 23)) {
        throw std::length_error("Forward shader storage needs 1 to 8388608 rows");
    }
    constexpr std::size_t kRowsPerLine = 1024;
    const auto            width        = std::min(rows.size(), kRowsPerLine);
    const auto            height       = (rows.size() + width - 1) / width;
    static_assert(sizeof(glm::vec4) == 16);
    Image data{
        {int(width * 4), int(height)},
        std::vector<std::uint8_t>(width * height * 16)
    };
    std::memcpy(data.pixels_.data(), rows.data(), rows.size() * 16);
    return std::make_shared<Texture>(std::move(data));
}

/**
 * @brief Use a negative one-based offset for graph controls followed by optional angular gains.
 * @param surface Standard parameters or null for a native non-standard material.
 * @param rows Shared forward storage.
 * @param camera Optional specialized channels for camera rays.
 * @param outputs Optional register triples produced by the shared camera program.
 * @return Signed response offset and normal-incidence dielectric reflectance.
 */
glm::vec2 PackForwardResponse(
    const MeshStandardParameters* surface,
    std::vector<glm::vec4>&       rows,
    const ViewResponse*           camera,
    const SignalOutputs*          outputs) {
    if (!surface) {
        return {};
    }
    if (!camera) {
        camera = surface->view_response_.get();
    }
    const auto  code = surface->ForwardScattering();
    const float ior  = std::clamp(
        surface->ior_, IsOpticalBoundary(surface->microfacet_) ? 1.e-5f : 1.f, code ? 1e6f : 3.f);
    const float f     = (ior - 1) / (ior + 1);
    float       index = 0;
    if (code || camera) {
        index = float(rows.size() + 1);
        if (code) {
            const auto& color  = surface->specular_color_;
            const bool  volume = surface->volume_filter_;
            index              = -index;
            rows.emplace_back(color.r_, color.g_, color.b_, float(code));
            rows.emplace_back(
                ior,
                std::clamp(surface->transmission_, 0.f, 1.f),
                surface->specular_intensity_,
                (camera ? 1.f : 0.f) + (volume ? 2.f : 0.f));
            if (volume) {
                const auto tint = surface->attenuation_color_;
                rows.emplace_back(tint.r_, tint.g_, tint.b_, 0.f);
            }
        }
        if (camera && outputs) {
            constexpr unsigned kRows = ViewResponse::COUNT * 3;
            rows.resize(rows.size() + kRows);
            outputs->Pack(*camera, std::span{rows}.last<kRows>());
        } else if (camera) {
            const auto count = camera->TraceRows();
            rows.resize(rows.size() + count);
            camera->PackTrace(std::span{rows}.last(count));
        }
    }
    return {index, f * f * surface->specular_intensity_};
}

/**
 * @brief Start a fresh namespace for storage offsets and retain reusable pages.
 */
void ForwardClosureTable::BeginFrame() {
    ++frame_;
    bindings_.clear();
}

/**
 * @brief Resolve source images, weight programs and independent surface parameters once per graph.
 * @param set Frozen graph with weights in traversal order.
 * @param rows Contiguous storage addressed by every draw in this submission.
 * @return Root record and the forward texture bindings.
 * @throws std::length_error For inexact float offsets or excessive image dimensions.
 */
ForwardClosureTable::Binding ForwardClosureTable::Pack(
    const ClosureSet&       set,
    std::vector<glm::vec4>& rows) {
    if (const auto it = bindings_.find(&set); it != bindings_.end()) {
        return it->second;
    }
    std::vector<Source> images, views;
    const auto          include = [&](const Source& view) {
        if (view && std::find(views.begin(), views.end(), view) == views.end()) {
            views.push_back(view);
            const auto& owner = Texture::ImageSource(view);
            if (std::find(images.begin(), images.end(), owner) == images.end()) {
                images.push_back(owner);
            }
        }
    };
    for (const auto& mask : set.masks_) {
        include(mask);
    }
    for (const auto& leaf : set.leaves_) {
        const auto& surface = *leaf.material_.Standard();
        include(leaf.material_.map_);
        include(surface.emissive_map_);
        include(surface.normal_map_);
        include(surface.metallic_roughness_map_);
    }
    auto& atlas     = atlases_.try_emplace(images, std::span{images}).first->second;
    atlas.frame_    = frame_;
    const auto base = rows.size();
    rows.emplace_back(set.leaves_.size(), 0, 0, 0);
    rows.resize(rows.size() + set.leaves_.size());
    const auto offsets = PackViews(views, atlas, rows);
    /*
     * Descriptors have absolute addresses in the frame buffer. Only
     * instructions hold texture view operands. Header and endpoint
     * rows must never be interpreted as code during relocation.
     */
    const auto relocate = [&](glm::vec4& row) {
        const auto flags = unsigned(row.x);
        const bool query = (flags & (kSvmOpMask | kSvmSaturate)) == unsigned(SvmOp::RAYCAST);
        if (query || ReadsImageView(flags)) {
            row.y = offsets.at(set.masks_.at(unsigned(row.y)).get());
        }
    };
    const auto append = [&](std::span<const glm::vec4> code) {
        for (auto row : code) {
            relocate(row);
            rows.push_back(row);
        }
    };
    const auto  start   = rows.size();
    const auto* signals = set.AppendFragmentSignals(rows);
    if (signals) {
        rows[base].y = float(start);
        rows[base].z = float(signals->code_.size());
        for (auto& row : std::span{rows}.subspan(start)) {
            relocate(row);
        }
    }
    for (std::size_t i = 0; i < set.leaves_.size(); ++i) {
        const auto& leaf    = set.leaves_[i];
        const auto* output  = signals ? &signals->outputs_[i] : nullptr;
        float       program = 0, length = 0;
        if (output && output->weight_ >= 0) {
            program = float(output->weight_);
            length  = -1.f;
        } else if (!signals) {
            program = float(rows.size());
            length  = float(leaf.ForwardRows().size());
            append(leaf.ForwardRows());
        }
        const auto& material = leaf.material_;
        const auto& surface  = *material.Standard();
        const auto  response =
            PackForwardResponse(&surface, rows, leaf.forward_response_.get(), output);
        /*
         * The per-channel programs follow fixed slot headers. Never
         * interpret a header or a BSDF parameter as an instruction.
         */
        const auto* camera =
            leaf.forward_response_ ? leaf.forward_response_.get() : surface.view_response_.get();
        if (!signals && camera && !set.masks_.empty()) {
            const auto count = camera->TraceRows() - 3 * ViewResponse::COUNT;
            for (auto& row : std::span{rows}.last(count)) {
                relocate(row);
            }
        }
        rows[base + 1 + i]  = {leaf.forward_weight_, program, length, float(rows.size())};
        const auto color    = material.color_;
        const auto glow     = surface.emissive_;
        const auto strength = surface.emissive_intensity_;
        const auto scale =
            surface.normal_map_ ? surface.normal_scale_ : decltype(surface.normal_scale_){0, 0};
        rows.emplace_back(color.r_, color.g_, color.b_, surface.roughness_);
        rows.emplace_back(
            glow.r_ * strength, glow.g_ * strength, glow.b_ * strength, surface.metalness_);
        rows.emplace_back(
            scale.x_,
            scale.y_,
            surface.normal_map_ ? float(surface.normal_map_space_) : 0.f,
            response.x);
        rows.emplace_back(
            offsets.at(material.map_.get()),
            offsets.at(surface.emissive_map_.get()),
            offsets.at(surface.normal_map_.get()),
            offsets.at(surface.metallic_roughness_map_.get()));
        rows.emplace_back(response.y, 0, 0, 0);
    }
    if (rows.size() > (1u << 23)) {
        throw std::length_error("forward graph storage exceeds 128 MiB");
    }
    return bindings_.emplace(&set, Binding{float(base + 1), atlas.pages_}).first->second;
}

/**
 * @brief Drop transient bindings and image pages unused in this submission.
 */
void ForwardClosureTable::EndFrame() {
    bindings_.clear();
    std::erase_if(atlases_, [&](const auto& entry) { return entry.second.frame_ != frame_; });
}

}

/**
 * @file sculpt-channels.cc
 * @brief Evaluate one-ring mask filters and masked color fills off the window thread.
 */
#include "sculpt-channels.h"
#include "pick-view.h"
#include "sculpt-tiles.h"
#include "sculpt-levels.h"
#include "sculpt-cache.h"
#include "sculpter/sculpter.h"
#include "topology.h"
#include "surface/mesh.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::Sr3d::Detail {
namespace {
constexpr auto kMask   = "v:sculpt:mask";
constexpr auto kPaint  = "v:topo:color";
constexpr auto kGroups = "f:sculpt:set";
}

bool HasLayer(const SculptResult& version, SculptLayer layer) {
    if (!version || (!version->sculpt_ && !version->cage_)) {
        return false;
    }
    if (version->tiles_ && version->tiles_->geometry_) {
        const auto& g = *version->tiles_->geometry_;
        switch (layer) {
        case SculptLayer::MASK:  return g.mask_.size() != 0;
        case SculptLayer::COLOR: return g.colors_.size() != 0;
        case SculptLayer::GROUP: return g.groups_.size() != 0;
        }
    }
    const auto& source = version->sculpt_ ? version->sculpt_ : version->cage_->channels_;
    if (!source) {
        return false;
    }
    switch (layer) {
    case SculptLayer::MASK:  return source->HasVertexProperty(kMask);
    case SculptLayer::COLOR: return source->HasVertexProperty(kPaint);
    case SculptLayer::GROUP: return source->HasFaceProperty(kGroups);
    }
    return false;
}

glm::vec3 BrushColor(uint32_t rgb) {
    const auto linear = [](uint32_t channel) {
        const float component = (channel & 255u) / 255.f;
        return component <= .04045f ? component / 12.92f
                                    : std::pow((component + .055f) / 1.055f, 2.4f);
    };
    return {linear(rgb >> 16), linear(rgb >> 8), linear(rgb)};
}

glm::vec3 GroupColor(int group) {
    constexpr std::array colors{
        glm::vec3(.32f, .78f, 1.f),
        glm::vec3(1.f, .47f, .19f),
        glm::vec3(.39f, .95f, .55f),
        glm::vec3(.84f, .49f, 1.f),
        glm::vec3(1.f, .83f, .18f),
        glm::vec3(1.f, .3f, .53f),
        glm::vec3(.15f, .95f, .88f),
        glm::vec3(.55f, .57f, 1.f)};
    return group > 0 ? colors[(group - 1) % colors.size()] : glm::vec3(1);
}

SculptResult EditChannel(
    const std::shared_ptr<const Cage>& cage,
    const SculptResult&                original,
    ChannelEdit                        edit,
    const SculptSettings&              settings,
    std::stop_token                    stop,
    SculptCache*                       cache,
    const TS::Sculpter::MaskRegion&    region) {
    if (!cage || settings.mask_ < 0 || settings.mask_ > 2 || stop.stop_requested()) {
        return {};
    }
    if (cache && !cache->Matches(cage, original)) {
        *cache = {};
        if (cage->corners_.size() >= 300000) {
            static_cast<void>(PrimeSculpt(cage, original, *cache, stop));
        }
    }
    if (stop.stop_requested()) {
        return {};
    }
    using Mode   = TS::Sculpter::MaskMode;
    using Status = TS::Sculpter::ChannelStatus;
    std::shared_ptr<TS::Surface::Mesh> target;
    const auto mode = std::array{Mode::PROTECT, Mode::INSIDE, Mode::DISABLED}.at(settings.mask_);
    Status     status;
    std::vector<uint32_t> touched;
    const bool            warm = cache && cache->Matches(cage, original);
    if (warm) {
        auto& session = *cache->session_;
        static_cast<void>(session.SetMaskMode(mode));
        status = session.ApplyChannel(
            edit, BrushColor(settings.color_), settings.group_, stop, &touched, region);
        if (status == Status::EDITED) {
            // Never match an older document if rendering is interrupted after publication.
            cache->source_.reset();
            cache->unedited_ = false;
            target           = session.Preview();
        }
    } else {
        const auto input = original && original->tiles_ && original->tiles_->geometry_
                               ? ResolveCage(*original)
                               : cage;
        const auto source =
            original && original->sculpt_ ? original->sculpt_ : SculptSurface(*input);
        if (!source || stop.stop_requested()) {
            return {};
        }
        status = TS::Sculpter::EditChannel(
            *source,
            target,
            edit,
            mode,
            BrushColor(settings.color_),
            settings.group_,
            stop,
            region);
    }
    if (status == Status::UNCHANGED) {
        return original;
    }
    if (status != Status::EDITED || stop.stop_requested()) {
        return {};
    }
    if ((warm && cache->baseline_) || (original && original->tiles_)) {
        const auto baseline = warm && cache->baseline_ ? cache->baseline_ : original;
        auto       result   = CarrySculptLevels(
            original,
            RenderTiles(
                baseline->cage_,
                target,
                baseline,
                touched,
                stop,
                touched.empty(),
                {},
                warm ? cache->session_->Geometry() : nullptr));
        if (warm && result) {
            cache->baseline_.reset();
            cache->last_   = result;
            cache->source_ = result->cage_;
        }
        return result;
    }
    auto result = CarrySculptLevels(original, SculptDisplay(target));
    if (result && original && original->level_) {
        result = EvaluateMesh(
            result->cage_, {.level_ = original->level_, .smooth_ = original->smooth_}, stop);
    }
    if (warm && result) {
        cache->source_ = result->cage_;
        cache->last_   = result;
    }
    return result;
}

SculptResult ApplyProjectedMask(
    const std::shared_ptr<const Cage>& cage,
    const SculptResult&                original,
    const ProjectedMask&               region,
    const SculptSettings&              settings,
    std::stop_token                    stop,
    SculptCache*                       cache) {
    if (!cage || stop.stop_requested()) {
        return {};
    }
    if (!region.Valid()) {
        return original;
    }
    const auto&               camera = region.Camera();
    ProjectedMask::Visibility visibility;
    if (!camera.through_) {
        if (cache && cache->Matches(cage, original)) {
            visibility = region.Visible(*cache->session_);
        }
        if (!visibility) {
            auto surface = original && original->tiles_ ? ResolveCage(*original) : cage;
            if (!surface || stop.stop_requested()) {
                return {};
            }
            auto view = std::make_shared<PickView>(
                std::make_shared<PickMesh>(surface),
                glm::mat4(1),
                camera.clip_,
                camera.size_,
                false);
            visibility = [view = std::move(view)](glm::dvec3 point) {
                return view->Visible(glm::vec3(point));
            };
        }
    }
    return EditChannel(
        cage,
        original,
        settings.invert_ ? ChannelEdit::UNMASK_REGION : ChannelEdit::MASK_REGION,
        settings,
        stop,
        cache,
        [&](glm::dvec3 point) { return region.Contains(point, visibility); });
}
}

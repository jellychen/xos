/**
 * @file sculpt.cc
 * @brief Evaluate a stroke against Turbo Shape on the document worker.
 */
#include "sculpt.h"
#include "sculpt-tip.h"
#include "sculpter/stroke/path.h"
#include "sculpt-catalog.h"
#include "sculpt-channels.h"
#include "reconstruction.h"
#include "project-part.h"
#include "sculpt-cache.h"
#include "sculpt-preview.h"
#include "sculpt-tiles.h"
#include "sculpt-levels.h"
#include "topology.h"
#include "sculpter/sculpter.h"
#include "soup/soup.h"
#include "surface/mesh.h"
#include <chrono>
#include <optional>
#include <stdexcept>
#include <cmath>
#include <array>
#include <algorithm>
#include <glm/geometric.hpp>

namespace XOS::Sr3d::Detail {
namespace {
namespace Sculpting = TS::Sculpter;
using Tool          = Sculpting::Tool;

/**
 * @brief Bridge document buffers to the native Soup interface without building halfedges.
 * @param cage Polygon slots in document order.
 * @return Native session, or null when the import requires cleanup or channel migration.
 */
std::shared_ptr<Sculpting::Session> OpenGeometry(const Cage& cage) {
    if (cage.channels_ || cage.corners_.size() < 300000 || cage.offsets_.empty() ||
        cage.offsets_.front() != 0 || cage.offsets_.back() != cage.corners_.size()) {
        return {};
    }
    for (size_t i = 1; i < cage.offsets_.size(); ++i) {
        const auto n = cage.offsets_[i] - cage.offsets_[i - 1];
        if (n < 3 || n > 4) {
            return {};
        }
    }
    TS::Soup soup(
        cage.points_.size(), 0, 0, 0, 0, cage.corners_.size(), 0, cage.offsets_.size() - 1, 0);
    std::copy(cage.points_.begin(), cage.points_.end(), soup.Vertices().View().begin());
    std::copy(cage.corners_.begin(), cage.corners_.end(), soup.FacesIndices().View().begin());
    auto sizes = soup.FacesVerticesCount().View();
    for (size_t i = 0; i < sizes.size(); ++i) {
        sizes[i] = cage.offsets_[i + 1] - cage.offsets_[i];
    }
    try {
        return std::make_shared<Sculpting::Session>(soup, 0);
    } catch (const std::invalid_argument&) {
        return {};
    }
}

/**
 * @brief Match the indexed rings to the worker's topology once, before the first preview.
 * @param cage Authored vertex order before import cleanup.
 * @param mesh Isolated editable surface.
 * @param original Previous document revision, possibly null.
 * @return Stable source for tiled rendering, or null for full re-evaluation.
 */
std::shared_ptr<const Cage> TileSource(
    const std::shared_ptr<const Cage>& cage,
    const TS::Surface::Mesh&           mesh,
    const SculptResult&                original) {
    if (original && original->tiles_) {
        return original->cage_;
    }
    if ((original && original->level_) || cage->corners_.size() < 300000 ||
        mesh.VerticesCount() != mesh.VerticesSize() || mesh.FacesCount() != mesh.FacesSize()) {
        return {};
    }
    /*
     * A seam collapse or removal of unused vertices changes indexing. Retain
     * the original import for undo, but use the cleaned rings for all edits.
     */
    auto source = cage;
    if (mesh.FacesSize() + 1 != cage->offsets_.size() ||
        mesh.VerticesSize() != cage->points_.size()) {
        source = SculptCage(mesh);
        if (!source) {
            return {};
        }
    }
    if (source->corners_.size() != mesh.FacesSize() * 3) {
        for (size_t i = 1; i < source->offsets_.size(); ++i) {
            const auto count = source->offsets_[i] - source->offsets_[i - 1];
            if (count < 3 || count > 4) {
                return {};
            }
        }
    }
    return source;
}
}

SculptProbe FreezeProbe(const SculptCache& cache) {
    if (!cache.session_) {
        return {};
    }
    auto query = cache.session_->FreezeRaycast();
    if (!query) {
        return {};
    }
    return [query = std::move(query)](const SculptRay& ray) -> std::optional<glm::dvec3> {
        const auto hit = query(ray.origin_, ray.direction_);
        if (!hit) {
            return {};
        }
        return hit->point_;
    };
}

/** @brief Warm the spatial index, connected-region scratch and tile geometry in one worker. */
bool PrimeSculpt(
    const std::shared_ptr<const Cage>& cage,
    const SculptResult&                original,
    SculptCache&                       cache,
    std::stop_token                    stop) {
    if (!cage || cage->points_.empty() || stop.stop_requested()) {
        return false;
    }
    if (cache.Matches(cage, original)) {
        return true;
    }
    cache = {};
    const auto input =
        original && original->tiles_ && original->tiles_->geometry_ ? ResolveCage(*original) : cage;
    if (!original || (!original->level_ && !original->sculpt_)) {
        if (auto session = OpenGeometry(*input)) {
            if (stop.stop_requested()) {
                return false;
            }
            session->ReserveSurfaceQuery(input->points_.size());
            auto baseline =
                original && original->tiles_ ? original : PrepareTiles(cage, *session, stop);
            if (!baseline || stop.stop_requested()) {
                return false;
            }
            cache.baseline_ = std::move(baseline);
            cache.session_  = std::move(session);
            cache.source_   = cage;
            cache.last_     = original;
            cache.unedited_ = !original;
            return true;
        }
    }
    auto mesh =
        original && original->sculpt_ ? original->sculpt_->MakeSnapshot() : SculptSurface(*input);
    if (!mesh || stop.stop_requested()) {
        return false;
    }
    auto session = std::make_shared<Sculpting::Session>(mesh, 0);
    if (stop.stop_requested()) {
        return false;
    }
    session->ReserveSurfaceQuery(mesh->VerticesSize());
    // Picking follows the authored surface even if subdivision or cleanup precludes tiling.
    if (auto source = TileSource(cage, *mesh, original)) {
        auto baseline =
            original && original->tiles_ ? original : PrepareTiles(source, *session, stop);
        if (!baseline || stop.stop_requested()) {
            return false;
        }
        cache.baseline_ = std::move(baseline);
    }
    cache.mesh_     = std::move(mesh);
    cache.session_  = std::move(session);
    cache.source_   = cage;
    cache.last_     = original;
    cache.unedited_ = !original;
    return true;
}

SculptResult Sculpt(
    const std::shared_ptr<const Cage>&               cage,
    const SculptResult&                              original,
    const SculptSettings&                            settings,
    const std::function<std::optional<SculptRay>()>& next,
    const std::function<void(SculptResult)>&         preview,
    std::stop_token                                  stop,
    SculptCache*                                     cache,
    const SculptIdle&                                idle,
    bool*                                            missedAnchor) {
    if (missedAnchor) {
        *missedAnchor = false;
    }
    if (!cage || stop.stop_requested() || !std::isfinite(settings.spacing_) ||
        settings.spacing_ <= 0.) {
        return {};
    }
    if (original && original->levels_ &&
        (settings.voxel_ > 0 || settings.adaptive_ ||
         kBrushes.at(settings.brush_) == Tool::DENSITY)) {
        return original;
    }
    if (settings.strength_ == 0 && settings.voxel_ <= 0) {
        return original;
    }
    if (settings.voxel_ > 0) {
        return Reconstruct({.cage_ = cage, .version_ = original}, settings.voxel_, true, stop)
            .candidate_;
    }
    SculptCache local;
    if (!cache) {
        cache = &local;
    }
    const bool geometryTool =
        !settings.adaptive_ && Sculpting::Session::SupportsGeometry(kBrushes.at(settings.brush_));
    if (geometryTool && !cache->Matches(cage, original) && cage->corners_.size() >= 300000) {
        if (!PrimeSculpt(cage, original, *cache, stop)) {
            return {};
        }
    }
    const bool resume = cache->Matches(cage, original) && (geometryTool || cache->mesh_);
    if (!resume) {
        *cache = {};
    }
    const auto input = !resume && original && original->tiles_ && original->tiles_->geometry_
                           ? ResolveCage(*original)
                           : cage;
    auto       mesh  = resume                          ? cache->mesh_
                       : original && original->sculpt_ ? original->sculpt_->MakeSnapshot()
                                                       : SculptSurface(*input);
    if (stop.stop_requested()) {
        return {};
    }
    if (!mesh && !resume) {
        throw std::invalid_argument("Cannot build a sculptable surface");
    }
    if (!resume) {
        cache->session_ = std::make_shared<Sculpting::Session>(mesh, 0);
        cache->mesh_    = mesh;
    }
    auto&      session       = *cache->session_;
    const bool fixedTopology = !settings.adaptive_ && kBrushes.at(settings.brush_) != Tool::DENSITY;
    const auto tileSource    = !fixedTopology     ? nullptr
                               : cache->baseline_ ? cache->baseline_->cage_
                               : !mesh            ? original->cage_
                                                  : TileSource(cage, *mesh, original);
    const bool tiled         = bool(tileSource);
    std::vector<uint32_t> touched;
    std::vector<uint64_t> changedBits;
    SculptResult          latest  = tiled && cache->baseline_ ? cache->baseline_ : original;
    bool                  dirty   = false;
    const auto            changed = [&] {
        dirty = true;
        if (tiled) {
            const auto bits = session.DenseChanges();
            if (bits.empty()) {
                session.AppendTouched(touched);
            } else {
                changedBits.resize(bits.size());
                for (size_t i = 0; i < bits.size(); ++i) {
                    changedBits[i] |= bits[i];
                }
            }
        }
    };
    const auto display = [&](const auto& surface) -> SculptResult {
        if (tiled) {
            if (latest && latest->tiles_ && touched.empty() && changedBits.empty()) {
                return latest;
            }
            latest = CarrySculptLevels(
                original,
                RenderTiles(
                    tileSource,
                    surface,
                    latest,
                    touched,
                    stop,
                    false,
                    changedBits,
                    session.Geometry()));
            touched.clear();
            changedBits.clear();
            return latest;
        }
        auto version = CarrySculptLevels(original, SculptDisplay(surface));
        if (!version || !original || !original->level_) {
            return version;
        }
        return EvaluateMesh(
            version->cage_, {.level_ = original->level_, .smooth_ = original->smooth_}, stop);
    };
    using Mask = Sculpting::MaskMode;
    static_cast<void>(session.SetMaskMode(
        std::array{Mask::PROTECT, Mask::INSIDE, Mask::DISABLED}.at(settings.mask_)));
    Sculpting::Brush brush(kBrushes.at(settings.brush_));
    brush.connected_only_   = settings.surface_only_;
    brush.front_faces_only_ = brush.connected_only_;
    brush.lock_boundary_    = settings.lock_boundary_;
    brush.color_            = BrushColor(settings.color_);
    brush.face_set_         = settings.group_;
    brush.detail_           = settings.detail_ > 0 ? settings.detail_ : 0.;
    brush.strength_         = settings.strength_ * .01;
    brush.invert_           = settings.invert_;
    brush.dynamic_topology_ = settings.adaptive_;
    brush.mirror_           = {
        bool(settings.symmetry_ & 1), bool(settings.symmetry_ & 2), bool(settings.symmetry_ & 4)};
    brush.falloff_ = TipFalloff(settings.falloff_);
    cache->source_.reset();
    auto baseline                          = std::move(cache->baseline_);
    cache->unedited_                       = false;
    using Clock                            = std::chrono::steady_clock;
    auto                         lastFrame = Clock::now();
    SculptResult                 published;
    std::optional<SculptPreview> rendering;
    const auto                   flush = [&] {
        if (!dirty || !preview || stop.stop_requested()) {
            return;
        }
        if (tiled && idle) {
            if (!rendering) {
                rendering.emplace(tileSource, original, latest, preview, stop);
            }
            lastFrame = Clock::now();
            rendering->Submit(session.Preview(), touched, changedBits, session.Geometry());
            dirty = false;
            return;
        }
        lastFrame = Clock::now();
        if (auto frame = display(session.Preview())) {
            published = frame;
            preview(std::move(frame));
            dirty = false;
        }
    };
    const auto present = [&](bool betweenRays) {
        using namespace std::chrono_literals;
        const auto now      = Clock::now();
        const auto deadline = lastFrame + 16ms;
        if (!betweenRays && now < deadline) {
            return;
        }
        if (!idle || !tiled) {
            if ((betweenRays && idle && idle(deadline) == SculptInputState::PAUSED) ||
                Clock::now() >= deadline) {
                flush();
            }
            return;
        }
        const auto status = idle(betweenRays ? deadline : now);
        if (status == SculptInputState::PAUSED && betweenRays) {
            flush();
            return;
        }
        const auto interval = status == SculptInputState::RELEASED  ? 160ms
                              : status == SculptInputState::BACKLOG ? 48ms
                                                                    : 16ms;
        if (Clock::now() - lastFrame >= interval) {
            flush();
        }
    };
    const auto observe = [&](Sculpting::StrokeEvent event) {
        using Event = Sculpting::StrokeEvent;
        switch (event) {
        case Event::CHANGED: changed(); break;
        case Event::START:
            if (!tiled || !preview || !idle || idle(Clock::now()) != SculptInputState::RELEASED) {
                flush();
            }
            break;
        case Event::STEP:
        case Event::INPUT:
            if (dirty && preview) {
                present(event == Event::INPUT);
            }
            break;
        case Event::FINISH:
            if (rendering) {
                published = rendering->Finish();
                latest    = published;
            }
            break;
        }
    };
    using Result       = Sculpting::StrokeResult;
    const auto outcome = Sculpting::ApplyRayStroke(
        session,
        brush,
        next,
        {.spacing_           = settings.spacing_ * .01,
         .detail_            = std::clamp(settings.density_, 5, 75) * .01,
         .pressure_strength_ = settings.pressure_strength_,
         .pressure_radius_   = settings.pressure_radius_},
        observe,
        stop);
    if (outcome != Result::COMMITTED) {
        if (missedAnchor) {
            *missedAnchor = outcome == Result::MISSED;
        }
        if (resume) {
            cache->source_   = cage;
            cache->unedited_ = !original;
            cache->baseline_ = std::move(baseline);
        }
        return outcome == Result::CANCELLED ? SculptResult{} : original;
    }
    // Fixed topology commits the exact preview snapshot. Topology tools can compact at pen-up.
    const bool unchanged = !dirty && published && fixedTopology;
    auto       result    = unchanged ? std::move(published) : display(session.Preview());
    if (result && !settings.adaptive_ && kBrushes[settings.brush_] != Tool::DENSITY) {
        // Preserve the session rest shape for displacement erasing across successive strokes.
        cache->source_ = result->cage_;
        cache->last_   = result;
    }
    if (!result) {
        throw std::runtime_error("Cannot display the sculpted surface");
    }
    return result;
}
}

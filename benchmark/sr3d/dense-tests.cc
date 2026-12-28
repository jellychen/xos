/**
 * @file dense-tests.cc
 * @brief Time actual window-independent sculpt, tile publication and version retention.
 */
#include "app/sr3d/model/sculpt.h"
#include "app/sr3d/model/sculpt-cache.h"
#include "app/sr3d/model/sculpt-channels.h"
#include "app/sr3d/model/mask-region.h"
#include <glm/ext/matrix_clip_space.hpp>
#include "app/sr3d/model/sculpt-tiles.h"
#include "app/sr3d/model/tile-layout.h"
#include <glm/geometric.hpp>
#include "components/nerion/scene/geometry.h"
#include <algorithm>
#include <cmath>
#include <string_view>
#include <chrono>
#include <ctime>
#include <future>
#include <fstream>
#include <stop_token>
#include <thread>
#include <utility>
#include <iostream>
#include <stdexcept>
#include <cstdlib>
#include <vector>
#if defined(__APPLE__)
#include <sys/resource.h>
#endif
namespace {
using namespace XOS::Sr3d::Detail;
using Clock = std::chrono::steady_clock;

/**
 * @brief Build a sheet with the same winding in both topology variants.
 * @param n Grid side in vertices.
 * @param quads Preserve four-corner rings until display.
 * @param wave Keep world extent and brush coverage fixed as density increases.
 * @return Indexed source independent of the editable surface.
 */
std::shared_ptr<Cage> Sheet(uint32_t n, bool quads, bool wave = false) {
    auto data = std::make_shared<Cage>();
    data->points_.reserve(n * n);
    data->corners_.reserve(6 * (n - 1) * (n - 1));
    data->offsets_.reserve(2 * (n - 1) * (n - 1) + 1);
    for (uint32_t y = 0; y < n; ++y) {
        for (uint32_t x = 0; x < n; ++x) {
            if (wave) {
                const float px = 300.f * (float(x) / (n - 1) - .5f);
                const float py = 300.f * (float(y) / (n - 1) - .5f);
                data->points_.emplace_back(px, py, 10 * std::sin(px * .04) * std::cos(py * .04));
            } else {
                data->points_.emplace_back(float(x), float(y), 0);
            }
            if (x + 1 == n || y + 1 == n) {
                continue;
            }
            uint32_t v       = x + y * n;
            auto&    corners = data->corners_;
            corners.insert(corners.end(), {v, v + 1, v + n + 1});
            if (!quads) {
                data->offsets_.push_back(corners.size());
                corners.insert(corners.end(), {v, v + n + 1});
            }
            corners.push_back(v + n);
            data->offsets_.push_back(data->corners_.size());
        }
    }
    return data;
}

/**
 * @brief Recompute the complete mesh independently of tile ownership or triangulation.
 * @param frame Tiled preview or retained history version of the wave grid.
 */
void CheckTileNormals(const SculptResult& frame) {
    const auto              cage = ResolveCage(*frame);
    std::vector<glm::dvec3> expected(cage->points_.size(), glm::dvec3(0.));
    for (size_t face = 0; face + 1 < cage->offsets_.size(); ++face) {
        const auto ring = cage->Face(face);
        const auto base = glm::dvec3(cage->points_[ring[0]]);
        glm::dvec3 area(0.);
        for (size_t i = 2; i < ring.size(); ++i) {
            area += glm::cross(
                glm::dvec3(cage->points_[ring[i - 1]]) - base,
                glm::dvec3(cage->points_[ring[i]]) - base);
        }
        for (auto v : ring) {
            expected[v] += glm::normalize(area);
        }
    }
    const auto& pieces = frame->tiles_->pieces_;
    const auto& layout = *frame->tiles_->layout_;
    size_t      shared = 0;
    for (size_t p = 0; p < pieces.size(); ++p) {
        if (!pieces[p]) {
            continue;
        }
        const auto vertices = pieces[p]->Vertices();
        shared += layout.index_.seams_[p].size();
        for (size_t i = 0; i < vertices.size(); ++i) {
            const auto& n     = vertices[i].normal_;
            const auto  id    = layout.index_.sources_[p][i];
            const auto  delta = glm::dvec3(n.x_, n.y_, n.z_) - glm::normalize(expected[id]);
            if (!(glm::length(delta) < 2.e-6)) {
                throw std::runtime_error("Tile normal differs from the complete polygon fan");
            }
        }
    }
    if (!shared) {
        throw std::runtime_error("The display test did not cross any tile boundaries");
    }
}

/**
 * @brief Exercise mixed faces, tile seams and the unmodified pre-stroke snapshot.
 */
void CheckMixedTiles() {
    const auto grid     = Sheet(320, true, true);
    const auto original = std::move(grid->corners_);
    grid->offsets_.resize(1);
    grid->corners_.clear();
    for (size_t i = 0; i < original.size(); i += 4) {
        auto& corners = grid->corners_;
        corners.insert(corners.end(), original.begin() + i, original.begin() + i + 3);
        if (i % 8 == 0) {
            grid->offsets_.push_back(corners.size());
            corners.insert(corners.end(), {original[i], original[i + 2]});
        }
        corners.push_back(original[i + 3]);
        grid->offsets_.push_back(corners.size());
    }
    SculptCache cache;
    if (!PrimeSculpt(grid, {}, cache) || !cache.baseline_) {
        throw std::runtime_error("Mixed topology did not use dense tiles");
    }
    const auto before = cache.baseline_;
    CheckTileNormals(before);
    const auto after = Sculpt(
        grid,
        {},
        {},
        [first = true]() mutable -> std::optional<SculptRay> {
            if (!first) {
                return {};
            }
            first = false;
            return SculptRay{
                { 0., 0., 300.},
                { 0., 0.,  -1.},
                {28., 0.,   0.}
            };
        },
        {},
        {},
        &cache);
    if (!after || !after->tiles_ || ResolveCage(*after)->points_ == grid->points_) {
        throw std::runtime_error("Missing mixed-grid deformation");
    }
    CheckTileNormals(after);
    CheckTileNormals(before);
}

/**
 * @brief Compare compact and general kernels, including overlapping reflections.
 * @param radius Brush radius in model units, far from the locked outer rim.
 * @param brush Brush preset ID used in each direction.
 * @param mirrors Enabled symmetry axes. The X reflection crosses an uneven surface.
 */
void CheckBlockReplay(double radius, int brush, int mirrors) {
    const auto grid = Sheet(416, false, true);
    if (mirrors & 4) {
        /*
         * Keep the wavy sheet on one side of the Z seam. Moving a vertex
         * through that plane correctly vetoes the entire candidate dab.
         * A 52-unit sphere still intersects the reflected side.
         */
        for (auto& point : grid->points_) {
            point.z += 16.f;
        }
    }
    const auto run = [&](bool lock, bool queued) {
        SculptCache cache;
        if (!PrimeSculpt(grid, {}, cache)) {
            throw std::runtime_error("Missing dense test surface");
        }
        SculptResult previous;
        const auto   idle = [queued](auto) {
            return queued ? SculptInputState::RELEASED : SculptInputState::PAUSED;
        };
        const auto preview = [](SculptResult frame) {
            if (!frame || !frame->tiles_) {
                throw std::runtime_error("Incomplete Draw preview");
            }
        };
        for (int pass = 0; pass < 2; ++pass) {
            int  i    = 0;
            auto next = Sculpt(
                grid,
                previous,
                {.brush_         = brush,
                 .symmetry_      = mirrors,
                 .strength_      = 28,
                 .invert_        = bool(pass),
                 .surface_only_  = true,
                 .lock_boundary_ = lock},
                [&]() -> std::optional<SculptRay> {
                    if (i > 12) {
                        return {};
                    }
                    const double x = -30. + i++ * 5.;
                    return SculptRay{
                        {     x, pass * 12., 300},
                        {     0,          0,  -1},
                        {radius,          0,   0},
                        false, .75f
                    };
                },
                preview,
                {},
                &cache,
                idle);
            if (!next || next == previous) {
                throw std::runtime_error(
                    "Empty block comparison for brush " + std::to_string(brush) + ", mirror mask " +
                    std::to_string(mirrors) + ", pass " + std::to_string(pass) +
                    (lock ? ", general" : ", compact"));
            }
            previous = std::move(next);
        }
        return ResolveCage(*previous);
    };
    // Force the two extremes of queue pressure on the same geometry.
    const auto compact = run(false, true);
    const auto general = run(true, false);
    if (compact->points_ == grid->points_ || compact->points_ != general->points_) {
        throw std::runtime_error("Block evaluation changed the committed coordinates");
    }
}

/**
 * @brief Ensure a blocked preview consumer cannot stall the next input or reorder the commit.
 */
void CheckPreviewHandoff() {
    const auto  grid = Sheet(416, false, true);
    SculptCache cache;
    if (!PrimeSculpt(grid, {}, cache)) {
        throw std::runtime_error("Cannot prepare tile handoff");
    }
    std::promise<void> started;
    auto               entered = started.get_future();
    std::promise<void> resumed;
    auto               ready  = resumed.get_future();
    int                sample = 0;
    int                frames = 0;
    SculptResult       latest;
    const auto         result = Sculpt(
        grid,
        {},
        {},
        [&]() -> std::optional<SculptRay> {
            if (sample == 1) {
                if (entered.wait_for(std::chrono::seconds(3)) != std::future_status::ready) {
                    throw std::runtime_error("Missing first preview");
                }
                resumed.set_value();
            }
            if (sample > 4) {
                return {};
            }
            return SculptRay{
                        {-40. + 20. * sample++, 0, 300},
                        {                    0, 0,  -1},
                        {                   30, 0,   0}
            };
        },
        [&](SculptResult frame) {
            if (!frames++) {
                started.set_value();
                if (ready.wait_for(std::chrono::seconds(3)) != std::future_status::ready) {
                    throw std::runtime_error("Preview blocked input");
                }
            }
            latest = std::move(frame);
        },
        {},
        &cache,
        [](auto) { return SculptInputState::PAUSED; });
    if (!result || result != latest || frames < 2 || !cache.Matches(grid, result)) {
        throw std::runtime_error("Final paused preview missing from history");
    }
    CheckTileNormals(result);
    std::stop_source cancel;
    const auto       aborted = Sculpt(
        grid,
        result,
        {},
        [first = true]() mutable -> std::optional<SculptRay> {
            if (!std::exchange(first, false)) {
                return {};
            }
            return SculptRay{
                      { 0, 0, 300},
                      { 0, 0,  -1},
                      {30, 0,   0}
            };
        },
        [&](SculptResult) { cancel.request_stop(); },
        cancel.get_token(),
        &cache,
        [](auto) { return SculptInputState::PAUSED; });
    if (aborted || !cancel.stop_requested()) {
        throw std::runtime_error("Cancelled preview committed a stroke");
    }
    CheckTileNormals(result);
}

/**
 * @brief A reversed, slanted sheet inside the radius must not tilt the front contact.
 * Exercise both the scalar and compact kernels with unrestricted spherical influence.
 */
void CheckFacing() {
    constexpr uint32_t n       = 184;
    auto               grid    = Sheet(n, false);
    const auto         total   = grid->points_.size();
    const auto         corners = grid->corners_.size();
    for (size_t i = 0; i < total; ++i) {
        auto point = grid->points_[i];
        point.z    = -5.f + (point.x - 92.f) * .04f;
        grid->points_.push_back(point);
    }
    for (size_t i = 0; i < corners; i += 3) {
        for (const size_t j : {0, 2, 1}) {
            grid->corners_.push_back(total + grid->corners_[i + j]);
        }
        grid->offsets_.push_back(grid->corners_.size());
    }
    for (bool lock : {false, true}) {
        SculptCache cache;
        if (!PrimeSculpt(grid, {}, cache)) {
            throw std::runtime_error("Cannot prepare opposite-facing sheets");
        }
        const auto frame = Sculpt(
            grid,
            {},
            {.surface_only_ = false, .lock_boundary_ = lock},
            [first = true]() mutable -> std::optional<SculptRay> {
                if (!std::exchange(first, false)) {
                    return {};
                }
                return SculptRay{
                    {92, 92, 300},
                    { 0,  0,  -1},
                    {30,  0,   0}
                };
            },
            {},
            {},
            &cache);
        if (!frame) {
            throw std::runtime_error("Missing two-sided Draw output");
        }
        const auto point = ResolveCage(*frame)->points_[92 * n + 92];
        if (point.x != 92.f || point.y != 92.f || !(point.z > 0.f)) {
            throw std::runtime_error("Rear-facing normals tilted the contact plane");
        }
    }
}

/**
 * @brief A large disk intersects both sheets, but the rear one has no surface path.
 * Include an exact collapse to exercise the normalized import cache as well.
 * @param reflected Exercise the mirrored path on a quad sheet or single Draw on triangles.
 */
void CheckSeparateSheets(bool reflected, uint32_t n = 176, double radius = 30.) {
    auto original = Sheet(n, reflected);
    auto back     = Sheet(n, false);
    for (auto& p : original->points_) {
        p.x -= 88;
    }
    for (auto point : back->points_) {
        point.x -= 88;
        point.z = -1;
        original->points_.push_back(point);
    }
    const auto start = original->corners_.size();
    for (auto id : back->corners_) {
        original->corners_.push_back(id + n * n);
    }
    for (size_t i = 1; i < back->offsets_.size(); ++i) {
        original->offsets_.push_back(start + back->offsets_[i]);
    }
    original->corners_.insert(original->corners_.end(), {0, 1, 2});
    original->offsets_.push_back(original->corners_.size());
    SculptCache cache;
    if (!PrimeSculpt(original, {}, cache) || !cache.baseline_ ||
        cache.baseline_->cage_->corners_.size() + 3 != original->corners_.size()) {
        throw std::runtime_error("Import cleanup lost dense tile support");
    }
    const auto before = cache.baseline_;
    auto       after  = Sculpt(
        original,
        {},
        {.symmetry_ = int(reflected)},
        [sent = false, radius]() mutable -> std::optional<SculptRay> {
            if (sent) {
                return {};
            }
            sent = true;
            return SculptRay{
                       {    40, 88, 80},
                       {     0,  0, -1},
                       {radius,  0,  0}
            };
        },
        {},
        {},
        &cache);
    if (!after || !after->tiles_ || !cache.Matches(after->cage_, after) ||
        after->tiles_->layout_ != before->tiles_->layout_) {
        throw std::runtime_error("Normalized surface did not reuse its partition");
    }
    const auto current = ResolveCage(*after);
    if (current->points_[88 * n + 128].z <= 0 ||
        (current->points_[88 * n + 48].z > 0) != reflected ||
        ResolveCage(*before)->points_ != original->points_) {
        throw std::runtime_error("Front sheet edit lost or undo baseline changed");
    }
    for (size_t i = n * n; i < current->points_.size(); ++i) {
        if (current->points_[i] != original->points_[i]) {
            throw std::runtime_error("Connected brush leaked onto a disconnected surface");
        }
    }
}

/**
 * @brief Time only the dirty-page display work for a moving circular footprint.
 * @param baseline Fully prepared immutable wave. Positions stay fixed for repeatability.
 */
void ReplayTiles(const SculptResult& baseline) {
    if (!baseline || !baseline->tiles_) {
        throw std::runtime_error("Missing initial tile layout");
    }
    auto                  previous = baseline;
    std::vector<double>   times;
    std::vector<double>   cpu;
    size_t                rebuilt = 0;
    std::vector<uint32_t> touched;
    for (int step = -2; step < 33; ++step) {
        touched.clear();
        const float center = -84.f + 5.2f * std::max(0, step);
        const auto& points = baseline->cage_->points_;
        for (size_t i = 0; i < points.size(); ++i) {
            const float dx = points[i].x - center;
            const float dy = points[i].y + 25.f;
            if (dx * dx + dy * dy <= 26.f * 26.f) {
                touched.push_back(static_cast<uint32_t>(i));
            }
        }
        const auto start = Clock::now();
        const auto tick  = std::clock();
        auto       frame = RenderTiles(
            baseline->cage_,
            baseline->sculpt_,
            previous,
            touched,
            {},
            false,
            {},
            baseline->tiles_->geometry_);
        const auto ticks = std::clock() - tick;
        const auto ms    = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (!frame || !frame->tiles_ || frame->tiles_->layout_ != baseline->tiles_->layout_) {
            throw std::runtime_error("Lost shared tile topology");
        }
        if (step >= 0) {
            times.push_back(ms);
            cpu.push_back(1000. * ticks / CLOCKS_PER_SEC);
            const auto& pieces = frame->tiles_->pieces_;
            for (size_t i = 0; i < pieces.size(); ++i) {
                if (pieces[i] == previous->tiles_->pieces_[i]) {
                    continue;
                }
                ++rebuilt;
                const auto& layout = *frame->tiles_->layout_;
                if (pieces[i] && layout.index_.quads_[i].empty() &&
                    (!pieces[i]->FixedTriangles() ||
                     pieces[i]->FixedTriangles() != layout.triangles_[i] ||
                     pieces[i]->Indices().data() !=
                         baseline->tiles_->pieces_[i]->Indices().data())) {
                    throw std::runtime_error("A sculpt revision copied fixed connectivity");
                }
            }
        }
        previous = std::move(frame);
    }
    if (rebuilt == 0) {
        throw std::runtime_error("No affected tiles rebuilt");
    }
    std::sort(times.begin(), times.end());
    std::sort(cpu.begin(), cpu.end());
    std::cerr << "Tiles process CPU ms p50 " << cpu[16] << std::endl;
    std::cerr << "Tiles ms p50 " << times[16] << " p95 " << times[31] << " max " << times.back()
              << " total rebuilt " << rebuilt << std::endl;
}

/**
 * @brief Compare displacement fields by vertex ID after all timed operations.
 * @param source Vertex positions before the first stroke.
 * @param edited Committed result of the second stroke.
 * @param path Native float XYZ deltas exported by blender-dense.py.
 */
void CompareDisplacements(const Cage& source, const Cage& edited, const char* path) {
    /*
     * Compare movement, not absolute positions. The two wave generators may
     * round their initial heights differently. Keep full three-axis errors.
     */
    std::ifstream input(path, std::ios::binary);
    double        energy = 0., reference = 0., error = 0., worst = 0.;
    size_t        intersection = 0, coverage = 0;
    for (size_t i = 0; i < source.points_.size(); ++i) {
        float values[3];
        if (!input.read(reinterpret_cast<char*>(values), sizeof(values))) {
            throw std::runtime_error("Missing or incomplete Blender displacement data");
        }
        const glm::dvec3 expected(values[0], values[1], values[2]);
        const glm::dvec3 actual(edited.points_[i] - source.points_[i]);
        const auto       diff = actual - expected;
        energy += glm::dot(actual, actual);
        reference += glm::dot(expected, expected);
        error += glm::dot(diff, diff);
        worst = std::max(worst, glm::length(diff));

        /*
         * Use the same measurable Z threshold as the Blender benchmark.
         */
        const bool a = std::abs(actual.z) > 1.e-5;
        const bool b = std::abs(expected.z) > 1.e-5;
        intersection += a && b;
        coverage += a || b;
    }
    if (input.peek() != std::ifstream::traits_type::eof() || !std::isfinite(error) ||
        !(reference > 0.) || !coverage) {
        throw std::runtime_error("Incompatible displacement fields");
    }
    std::cerr << "Displacement ratio " << std::sqrt(energy / reference) << " relative L2 error "
              << std::sqrt(error / reference) << " max error " << worst << " changed intersection "
              << intersection << " union " << coverage << std::endl;
}

/**
 * @brief Cancel a large mirrored stamp while the geometry worker is busy.
 * @param original Untouched wave sheet shared by all trials.
 * @param cache Primed session that must survive every cancellation.
 * @throws std::runtime_error If the stroke commits, a cache entry changes or no ray is read.
 */
void ReplayCancellation(const std::shared_ptr<Cage>& original, SculptCache& cache) {
    /*
     * Keep timings separate from correctness checks. A fast machine may
     * finish the first dab before the timer fires. Report those idle cases.
     */
    SculptSettings settings;
    settings.symmetry_  = 3;
    const auto session  = cache.session_;
    const auto baseline = cache.baseline_;
    for (unsigned trial = 0; trial < 10; ++trial) {
        /*
         * Only the timer writes the timestamp. Joining before reading avoids
         * introducing a shared clock or an observer in the hot brush loop.
         */
        std::stop_source  stop;
        Clock::time_point requested;
        std::jthread      timer;
        bool              idle = false;
        const auto        next = [&]() -> std::optional<SculptRay> {
            if (timer.joinable()) {
                idle = true;
                timer.join();
                return {};
            }
            timer = std::jthread([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                requested = Clock::now();
                stop.request_stop();
            });
            return SculptRay{
                       {-45., -25., 340.},
                       {  0.,   0.,  -1.},
                       { 26.,   0.,   0.}
            };
        };
        const auto result   = Sculpt(original, {}, settings, next, {}, stop.get_token(), &cache);
        const auto returned = Clock::now();
        if (timer.joinable()) {
            timer.join();
        }
        if (!stop.stop_requested() || result || !cache.Matches(original, {}) ||
            cache.session_ != session || cache.baseline_ != baseline) {
            throw std::runtime_error("Cancelled stamp changed the warm session");
        }
        const auto delay = std::chrono::duration<double, std::milli>(returned - requested);
        std::cerr << "Cancel ms " << delay.count() << " idle " << idle << std::endl;
    }
}

/**
 * @brief Replay two complete strokes with optional 60 Hz input and no graphics backend.
 * @param original Wave sheet in model units.
 * @param cache Prepared session, primed before timing.
 * @param live Pace rays and time CPU preview deliveries in the interactive path.
 * @param scenario Draw, mirrored Draw or a Smooth stroke at shared default strength.
 * @param reference Optional Blender displacement file for the unmirrored Draw run.
 */
void Replay(
    const std::shared_ptr<Cage>& original,
    SculptCache&                 cache,
    bool                         live,
    std::string_view             scenario,
    const char*                  reference) {
    /*
     * Keep pressure, radius, spacing and rays identical between scenarios.
     */
    SculptSettings settings;
    if (scenario == "smooth") {
        settings.brush_ = 0;
    } else if (scenario == "mirror-x") {
        settings.symmetry_ = 1;
    } else if (scenario == "mirror-y") {
        settings.symmetry_ = 2;
    } else if (scenario == "mirror-xy") {
        settings.symmetry_ = 3;
    } else if (scenario != "draw") {
        throw std::runtime_error("Unknown dense stroke scenario");
    }
    SculptResult previous;
    for (int stroke = 0; stroke < 2; ++stroke) {
        const double                      y      = stroke * 50. - 25;
        const auto                        start  = Clock::now();
        const auto                        tick   = std::clock();
        int                               sample = 0;
        std::vector<double>               deliveries;
        std::function<void(SculptResult)> preview;
        SculptIdle                        idle;
        if (live) {
            preview = [&](SculptResult frame) {
                if (!frame || !frame->tiles_) {
                    throw std::runtime_error("Missing live preview");
                }
                deliveries.push_back(
                    std::chrono::duration<double, std::milli>(Clock::now() - start).count());
            };
            idle = [&](auto deadline) {
                const auto due = start + std::chrono::microseconds(sample * 1000000 / 60);
                std::this_thread::sleep_until(std::min(due, deadline));
                if (sample > 60) {
                    return SculptInputState::RELEASED;
                }
                return Clock::now() < due ? SculptInputState::PAUSED : SculptInputState::PENDING;
            };
        }
        auto result = Sculpt(
            original,
            previous,
            settings,
            [&]() -> std::optional<SculptRay> {
                if (sample > 60) {
                    return {};
                }
                if (live) {
                    std::this_thread::sleep_until(
                        start + std::chrono::microseconds(sample * 1000000 / 60));
                }
                return SculptRay{
                    {sample++ * 2.8 - 84., y, 340},
                    {                   0, 0,  -1},
                    {                  26, 0,   0}
                };
            },
            preview,
            {},
            &cache,
            idle);
        const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (!result || !result->tiles_ || result == previous || sample != 61 ||
            !cache.Matches(original, result)) {
            throw std::runtime_error("Incomplete dense stroke");
        }
        std::cerr << "Stroke process CPU ms " << 1000. * (std::clock() - tick) / CLOCKS_PER_SEC
                  << std::endl;
        if (live) {
            if (deliveries.size() < 2) {
                throw std::runtime_error("No continuous preview");
            }
            std::vector<double> gaps;
            for (size_t i = 1; i < deliveries.size(); ++i) {
                gaps.push_back(deliveries[i] - deliveries[i - 1]);
            }
            std::sort(gaps.begin(), gaps.end());
            std::cerr << "CPU previews " << deliveries.size() << " first ms " << deliveries.front()
                      << " gap p95 " << gaps[(gaps.size() * 95 - 1) / 100] << " max " << gaps.back()
                      << " commit after last scheduled ray ms " << ms - 1000. << std::endl;
        } else {
            std::cerr << "Unpaced stroke " << stroke << " ms " << ms << std::endl;
        }
        previous = std::move(result);
    }
    const auto edited = ResolveCage(*previous);
    if (reference) {
        CompareDisplacements(*original, *edited, reference);
    }
    size_t changed = 0;
    for (size_t i = 0; i < original->points_.size(); ++i) {
        changed += std::abs(edited->points_[i].z - original->points_[i].z) > 1.e-5;
    }
    std::cerr << "Displaced vertices " << changed << std::endl;
    if (changed < original->points_.size() / 10 || edited->corners_ != original->corners_) {
        throw std::runtime_error("Missing coverage or modified face rings");
    }
}
}

int main(int argc, char** argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 320;
    if (n < 256 || n > 2240) {
        return 1;
    }
    if (argc == 1) {
        CheckSeparateSheets(false);
        CheckSeparateSheets(true);
        CheckSeparateSheets(false, 208, 48.);
        CheckSeparateSheets(true, 208, 48.);
        CheckBlockReplay(30., 6, 0);
        CheckBlockReplay(52., 6, 0);
        CheckBlockReplay(52., 6, 1);
        CheckBlockReplay(52., 6, 3);
        CheckBlockReplay(52., 6, 7);
        CheckBlockReplay(52., 0, 0);
        CheckPreviewHandoff();
        CheckFacing();
        CheckMixedTiles();
    }
    const bool quads  = argc > 2 && std::string_view(argv[2]) == "quad";
    const bool tiles  = argc > 3 && std::string_view(argv[3]) == "tiles";
    const bool live   = argc > 3 && std::string_view(argv[3]) == "live";
    const bool cancel = argc > 3 && std::string_view(argv[3]) == "cancel";
    const bool wave =
        tiles || live || cancel || (argc > 3 && std::string_view(argv[3]) == "stroke");
    auto original = Sheet(n, quads, wave);
    std::cerr << "Display triangles " << 2 * (n - 1) * (n - 1) << std::endl;
    SculptCache cache;
    const auto  setup = Clock::now();
    if (!PrimeSculpt(original, {}, cache)) {
        throw std::runtime_error("Cannot prepare indexed sculpt");
    }
    std::cerr << "Preparation ms "
              << std::chrono::duration<double, std::milli>(Clock::now() - setup).count()
              << std::endl;
    if (cancel) {
        ReplayCancellation(original, cache);
        return 0;
    }
    if (tiles) {
        ReplayTiles(cache.baseline_);
    }
    if (wave) {
        const std::string_view scenario = argc > 4 ? argv[4] : "draw";
        if (argc > 5 && (quads || scenario != "draw" || argc != 6)) {
            throw std::runtime_error("Blender reference requires a triangular Draw replay");
        }
        Replay(original, cache, live, scenario, argc > 5 ? argv[5] : nullptr);
        return 0;
    }
    const auto indexed = FreezeProbe(cache);
    if (!indexed || !indexed(SculptRay{
                        {n * .46, n * .51, 700},
                        {      0,       0,  -1}
    })) {
        throw std::runtime_error("Dense surface probe missed");
    }
    std::vector<SculptResult> history;
    std::vector<double>       samples;
    double                    rebuilt = 0;
    for (int stroke = 0; stroke <= 32; ++stroke) {
        const double x        = n * .46 + stroke * 1.65;
        auto         previous = history.empty() ? nullptr : history.back();
        const auto   start    = Clock::now();
        auto         result   = Sculpt(
            original,
            previous,
            {.brush_ = 6, .strength_ = 5},
            [=, i = 0]() mutable -> std::optional<SculptRay> {
                if (i++) {
                    return {};
                }
                return SculptRay{
                              { x, n * .51, 700},
                              { 0,       0,  -1},
                              {12,       0,   0}
                };
            },
            {},
            {},
            &cache);
        const auto duration =
            std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (!result || !result->tiles_ || result == previous) {
            throw std::runtime_error("Dense dab rejected");
        }
        if (stroke == 0) {
            size_t indices = 0;
            for (const auto& piece : result->tiles_->pieces_) {
                if (!piece) {
                    continue;
                }
                indices += piece->Indices().size();
                for (auto index : piece->Indices()) {
                    if (index >= piece->Vertices().size()) {
                        throw std::runtime_error("Invalid tile corner");
                    }
                }
            }
            if (indices != 6u * (n - 1) * (n - 1)) {
                throw std::runtime_error("Missing display triangles");
            }
            std::cerr << "First prepared stroke ms " << duration << " pieces "
                      << result->tiles_->pieces_.size() << std::endl;
        } else {
            size_t changed = 0;
            for (size_t i = 0; i < result->tiles_->pieces_.size(); ++i) {
                changed += result->tiles_->pieces_[i] != previous->tiles_->pieces_[i];
            }
            if (!changed || changed == result->tiles_->pieces_.size()) {
                throw std::runtime_error("No tile reuse");
            }
            rebuilt += changed;
            samples.push_back(duration);
        }
        history.push_back(result);
    }
    std::sort(samples.begin(), samples.end());
    std::cerr << "Warm ms p50 " << samples[15] << " p95 " << samples[30] << " max "
              << samples.back() << " mean rebuilt pieces " << rebuilt / samples.size() << std::endl;
#if defined(__APPLE__)
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    std::cerr << "Peak RSS MiB " << usage.ru_maxrss / 1048576. << std::endl;
#endif
    if (cache.Matches(original, {})) {
        throw std::runtime_error("Source reused a modified session");
    }
    const auto channelStart = Clock::now();
    auto       masked       = Sculpt(
        original,
        history.back(),
        {.brush_ = 37, .strength_ = 100},
        [=, first = true]() mutable -> std::optional<SculptRay> {
            if (!first) {
                return {};
            }
            first = false;
            return SculptRay{
                            {n * .44, n * .5, 700},
                            {      0,      0,  -1},
                            {     12,      0,   0}
            };
        },
        {},
        {},
        &cache);
    if (!masked || !masked->tiles_ || !HasLayer(masked, SculptLayer::MASK)) {
        throw std::runtime_error("Dense mask failed");
    }
    const auto session = cache.session_;
    auto       grown   = EditChannel(original, masked, ChannelEdit::GROW, {}, {}, &cache);
    if (!grown || grown == masked || !grown->tiles_ || !cache.Matches(original, grown) ||
        session != cache.session_) {
        throw std::runtime_error("Dense channel lost the spatial index");
    }
    size_t touched = 0;
    for (size_t i = 0; i < masked->tiles_->pieces_.size(); ++i) {
        touched += grown->tiles_->pieces_[i] != masked->tiles_->pieces_[i];
    }
    if (!touched || touched == masked->tiles_->pieces_.size()) {
        throw std::runtime_error("Sparse channel tile reuse failed");
    }
    std::cerr << "Mask stamp plus grow ms "
              << std::chrono::duration<double, std::milli>(Clock::now() - channelStart).count()
              << " changed pieces " << touched << " / " << grown->tiles_->pieces_.size()
              << std::endl;
    const auto regionStart = Clock::now();
    MaskCamera camera{
        glm::orthoRH_NO(0.f, float(n), float(n), 0.f, -100.f, 100.f), {n, n},
              true
    };
    ProjectedMask lasso(
        {
            MaskShape::LASSO, false, {{32, 32}, {96, 36}, {84, 96}, {65, 67}, {40, 87}}
    },
        camera,
        0);
    auto projected = EditChannel(
        original, grown, ChannelEdit::MASK_REGION, {}, {}, &cache, [&](glm::dvec3 point) {
            return lasso.Contains(point);
        });
    if (!projected || projected == grown || !projected->tiles_ ||
        !cache.Matches(original, projected) || session != cache.session_) {
        throw std::runtime_error("Dense projected mask lost the sculpt index");
    }
    size_t changed = 0;
    for (size_t i = 0; i < grown->tiles_->pieces_.size(); ++i) {
        changed += projected->tiles_->pieces_[i] != grown->tiles_->pieces_[i];
    }
    if (!changed || changed == grown->tiles_->pieces_.size()) {
        throw std::runtime_error("Projected mask invalidated all tiles");
    }
    std::cerr << "Through lasso ms "
              << std::chrono::duration<double, std::milli>(Clock::now() - regionStart).count()
              << " changed pieces " << changed << " / " << grown->tiles_->pieces_.size()
              << std::endl;
    camera.through_ = false;
    const ProjectedMask visible(
        {
            MaskShape::LASSO, false, {{110, 32}, {174, 36}, {162, 96}, {143, 67}, {118, 87}}
    },
        camera,
        0);
    const auto visibleStart = Clock::now();
    auto       front = ApplyProjectedMask(original, projected, visible, {.brush_ = 37}, {}, &cache);
    if (!front || front == projected || !front->tiles_ || !cache.Matches(original, front) ||
        session != cache.session_) {
        throw std::runtime_error("Visible-only lasso failed to retain the active index");
    }
    std::cerr << "Visible lasso ms "
              << std::chrono::duration<double, std::milli>(Clock::now() - visibleStart).count()
              << std::endl;
    if (n < 1000) {
        auto fill = EditChannel(original, grown, ChannelEdit::FILL_COLOR, {.mask_ = 1}, {}, &cache);
        if (!fill || !HasLayer(fill, SculptLayer::COLOR) || HasLayer(grown, SculptLayer::COLOR)) {
            throw std::runtime_error("Dense fill isolation failed");
        }
        auto clear = EditChannel(original, fill, ChannelEdit::CLEAR_MASK, {}, {}, &cache);
        auto plain = EditChannel(original, clear, ChannelEdit::CLEAR_COLOR, {}, {}, &cache);
        if (!plain || ResolveCage(*plain)->channels_ || HasLayer(plain, SculptLayer::COLOR)) {
            throw std::runtime_error("Cleared channel reappeared");
        }
        auto first = ResolveCage(*history.front()), last = ResolveCage(*history.back());
        if (first->points_ == last->points_ || first->points_ == original->points_ ||
            first->corners_ != original->corners_ ||
            first->points_ != ResolveCage(*history.front())->points_) {
            throw std::runtime_error("Dense history was not isolated");
        }
    }
}

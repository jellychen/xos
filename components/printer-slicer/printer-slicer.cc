/**
 * @file
 * @brief Dispatches the configurable slicing chain and manages worker lifetimes.
 */

#include "printer-slicer.h"

#include "formats/slice-for-gcode.h"

#include "passes/contours/slice-contours.h"
#include "geometry/edge-index.h"
#include "geometry/path-widths.h"
#include "mesh/mesh-index.h"
#include "passes/layer-plan/plan-layers.h"
#include "passes/infill/hatch-fill.h"
#include "passes/walls/offset-walls.h"
#include "passes/supports/build-supports.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

#if defined(PRINTER_SLICER_HAS_THREADS)
#include <thread>
#endif

namespace XOS::PrinterSlicer {

namespace {

using namespace Detail;

/**
 * @brief Validates configuration before the job allocates workspace.
 * @param pipeline Built-in slicing controls.
 * @param timing Actual printer and motion model for balanced supports.
 * @return Failure or NONE.
 */
SliceError CheckOptions(const Pipeline& pipeline, const SupportTiming& timing) noexcept {
    const auto&  options = pipeline.options_;
    const double height  = options.layer_height_;
    const double width   = options.line_width_;
    if (!(height >= 0.01 && height <= 5.0) || !(width >= 0.02 && width <= 10.0) ||
        !(options.first_layer_height_ >= 0 && options.first_layer_height_ <= 5.0) ||
        !(options.minimum_layer_height_ >= 0.01 && options.minimum_layer_height_ <= 5.0) ||
        !(options.cusp_tolerance_ >= 0 && options.cusp_tolerance_ <= 5.0) ||
        (options.cusp_tolerance_ > 0.0 && options.minimum_layer_height_ > height) ||
        (options.generate_toolpaths_ && (height > width || options.first_layer_height_ > width)) ||
        !(options.infill_density_ >= 0 && options.infill_density_ <= 1.0) ||
        !(options.bridge_anchor_mm_ >= 0.0 && options.bridge_anchor_mm_ <= 1e6) ||
        !(options.cavity_bridge_span_mm_ >= 0.0 && options.cavity_bridge_span_mm_ <= 1e6) ||
        !std::isfinite(options.infill_angle_) || options.wall_count_ > 64 ||
        options.top_layers_ > 64 || options.bottom_layers_ > 64 || options.max_layers_ == 0 ||
        options.max_layers_ > 1000000 || options.max_paths_per_layer_ == 0 ||
        options.max_paths_per_layer_ > 1000000 || options.max_support_search_steps_ == 0 ||
        options.workers_ > 256) {
        return {ErrorCode::INVALID_OPTIONS, "One or more slicing options are out of range."};
    }
    const auto support = pipeline.GetSupportProfile();
    const auto checked = support.Validate(width);
    if (checked.code_ != ErrorCode::NONE) {
        return checked;
    }
    const auto* mechanics = options.ActiveSupportMechanics();
    if (options.generate_toolpaths_ && support.enabled_ &&
        support.pattern_ == SupportPattern::AUTO && mechanics &&
        mechanics->web_sizing_ == SupportWebSizing::BALANCED &&
        (!timing.gcode_.IsValid() || !timing.motion_.IsValid())) {
        return {ErrorCode::INVALID_OPTIONS, "Invalid machine profile for balanced support timing."};
    }
    if (options.generate_supports_ && !options.support_contact_edits_.empty()) {
        if (options.support_pattern_ != SupportPattern::AUTO || !options.generate_toolpaths_ ||
            options.support_contact_edits_.size() > 200000) {
            return {ErrorCode::INVALID_OPTIONS, "Contact edits require automatic support paths."};
        }
        for (const auto& edit : options.support_contact_edits_) {
            if (!std::isfinite(edit.sampled_.x) || !std::isfinite(edit.sampled_.y) ||
                !std::isfinite(edit.sampled_.z) || !std::isfinite(edit.position_.x) ||
                !std::isfinite(edit.position_.y)) {
                return {
                    ErrorCode::INVALID_OPTIONS, "Invalid automatic support contact coordinate."};
            }
        }
    }
    return {};
}

/**
 * @brief Runs the first interceptor that takes responsibility for a stage.
 * @param pipeline Ordered handlers and cancellation token.
 * @param stage Stage being dispatched.
 * @param context Borrowed and stage-scoped job data.
 * @return PASS to call the default, HANDLED to continue, or failure.
 */
StageResult Dispatch(const Pipeline& pipeline, Stage stage, const StageContext& context) noexcept {
    for (std::size_t i = 0; i < pipeline.handlers_.size(); ++i) {
        if (context.stop_.stop_requested()) {
            return SliceError{ErrorCode::CANCELLED, "Cancelled before a stage interceptor.", i};
        }
        try {
            if (!pipeline.handlers_[i]) {
                continue;
            }
            const auto result = pipeline.handlers_[i](stage, context);
            if (const auto* failure = std::get_if<SliceError>(&result)) {
                if (failure->code_ == ErrorCode::NONE) {
                    return SliceError{
                        ErrorCode::HANDLER_FAILED, "Handler returned an empty error.", i};
                }
                return *failure;
            }
            if (std::get<StageAction>(result) == StageAction::HANDLED) {
                return StageAction::HANDLED;
            }
        } catch (const std::bad_alloc&) {
            return SliceError{ErrorCode::RESOURCE_LIMIT, "Handler exhausted memory.", i};
        } catch (...) {
            return SliceError{ErrorCode::HANDLER_FAILED, "Stage handler threw an exception.", i};
        }
    }
    return StageAction::PASS;
}

/**
 * @brief Executes independent layer work with bounded, deterministic error collection.
 * @param count Number of layer jobs.
 * @param options Worker preference.
 * @param stop Cooperative cancellation.
 * @param run Callable that processes one layer and reports failure.
 * @return Failure with its layer index, or NONE.
 * @throws std::bad_alloc If worker status storage cannot be allocated.
 */
template <typename Work>
SliceError
RunLayers(std::size_t count, const SliceOptions& options, StopToken stop, const Work& run) {
    /*
     * Both execution modes report the same error and layer index. Exceptions
     * never escape into std::thread, including during partial pool startup.
     */
    const auto execute = [&](std::size_t i) noexcept -> SliceError {
        try {
            return run(i);
        } catch (const std::bad_alloc&) {
            return {ErrorCode::RESOURCE_LIMIT, "Worker exhausted memory."};
        } catch (...) {
            return {ErrorCode::INTERNAL_ERROR, "Worker could not complete the layer."};
        }
    };

#if defined(PRINTER_SLICER_HAS_THREADS)
    /*
     * Amortize automatic worker creation over at least a few layers. A target
     * without std::jthread can still process independent layers in parallel.
     */
    const auto hardware = std::max(1u, std::thread::hardware_concurrency());
    const auto workers  = options.workers_ == 0 ? std::min<std::size_t>(hardware, (count + 3) / 4)
                                                : std::min(options.workers_, count);
    if (workers > 1) {
        /*
         * Each worker owns one result slot. Work is assigned in ascending
         * order, so every layer below the first failure has already started.
         */
        std::vector<SliceError>  failures(workers);
        std::atomic<std::size_t> next{0};
        std::atomic<std::size_t> firstFailed{count};
        const auto               worker = [&](std::size_t slot) noexcept {
            while (!stop.stop_requested()) {
                const auto i = next.fetch_add(1, std::memory_order_relaxed);
                if (i >= firstFailed.load(std::memory_order_relaxed)) {
                    return;
                }
                if (auto error = execute(i)) {
                    error.index_   = i;
                    failures[slot] = error;
                    auto first     = firstFailed.load(std::memory_order_relaxed);
                    while (first > i && !firstFailed.compare_exchange_weak(
                                            first, i, std::memory_order_relaxed)) {
                    }
                    return;
                }
            }
        };

        /*
         * Allocate before any thread starts. On resource exhaustion the
         * calling thread and all successfully started workers drain the queue.
         */
        std::vector<std::thread> pool;
        pool.reserve(workers - 1);
        for (std::size_t i = 1; i < workers; ++i) {
            try {
                pool.emplace_back(worker, i);
            } catch (...) {
                break;
            }
        }
        worker(0);
        for (auto& thread : pool) {
            thread.join();
        }
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while processing layers."};
        }
        const auto first = firstFailed.load(std::memory_order_relaxed);
        if (first < count) {
            for (const auto& failure : failures) {
                if (failure.index_ == first) {
                    return failure;
                }
            }
        }
        return {};
    }
#else
    static_cast<void>(options);
#endif

    /*
     * Serial execution needs no worker queue, atomics or per-layer result buffer.
     */
    for (std::size_t i = 0; i < count; ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while processing layers."};
        }
        if (auto error = execute(i)) {
            error.index_ = i;
            return error;
        }
    }
    if (stop.stop_requested()) {
        return {ErrorCode::CANCELLED, "Cancelled while processing layers."};
    }
    return {};
}

/**
 * @brief Checks custom toolpaths before publication.
 * @param layers Produced layers.
 * @param options Path output limits.
 * @param stop Cooperative cancellation.
 * @return Failure or NONE.
 */
SliceError
CheckPaths(const std::vector<Layer>& layers, const SliceOptions& options, StopToken stop) noexcept {
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while checking paths.", i};
        }
        const auto& layer = layers[i];
        if (layer.paths_.size() > options.max_paths_per_layer_) {
            return {ErrorCode::RESOURCE_LIMIT, "Toolpath limit exceeded.", i};
        }
        for (const auto& path : layer.paths_) {
            if (path.points_.size() < (path.closed_ ? 3u : 2u) ||
                !HasValidWidths(path, layer.top_z_ - layer.bottom_z_) ||
                path.role_ < PathRole::OUTER_WALL || path.role_ > PathRole::IRONING) {
                return {ErrorCode::INVALID_TOOLPATH, "Invalid path geometry or bead width.", i};
            }
            for (const auto point : path.points_) {
                if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
                    return {ErrorCode::INVALID_TOOLPATH, "Path contains a nonfinite point.", i};
                }
            }
        }
    }
    return {};
}

/**
 * @brief Relocates perimeter seams before support timing without changing deposited segments.
 * @param layers Planned model toolpaths in deposition order.
 * @param stop Cooperative cancellation token.
 * @return NONE or a cancellation error.
 */
SliceError PlaceWallStarts(std::span<Layer> layers, StopToken stop) {
    std::optional<glm::dvec2> last;
    for (auto& layer : layers) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while placing wall starts."};
        }
        for (auto& path : layer.paths_) {
            auto& points = path.points_;
            if (path.closed_ && last &&
                (path.role_ == PathRole::OUTER_WALL || path.role_ == PathRole::INNER_WALL)) {
                const auto closest =
                    std::ranges::min_element(points, std::less<>{}, [&](glm::dvec2 p) {
                        return glm::dot(p - *last, p - *last);
                    });
                const auto offset = closest - points.begin();
                std::rotate(points.begin(), closest, points.end());
                if (!path.segment_widths_.empty()) {
                    auto& widths = path.segment_widths_;
                    std::rotate(widths.begin(), widths.begin() + offset, widths.end());
                }
            }
            last = path.closed_ ? points.front() : points.back();
        }
    }
    return {};
}

/**
 * @brief Runs mesh validation and each enabled stage on private job data.
 * @param view Borrowed input mesh.
 * @param pipeline Stage and worker configuration.
 * @param timing Machine settings for the optional support timing comparison.
 * @param original Optional retained geometry in the original coordinate frame.
 * @return The complete job output or its first failure.
 */
SliceResult RunPipeline(
    const MeshView&      view,
    const Pipeline&      pipeline,
    OriginalMesh*        original,
    const SupportTiming& timing) {
    const auto& options = pipeline.options_;
    const auto  stop    = pipeline.stop_;
    auto        error   = CheckOptions(pipeline, timing);
    if (error.code_ != ErrorCode::NONE) {
        return error;
    }
    if (stop.stop_requested()) {
        return SliceError{ErrorCode::CANCELLED, "Cancelled before indexing the mesh."};
    }
    MeshIndex    mesh;
    const double contactPitch =
        options.generate_toolpaths_ && options.generate_supports_ &&
                options.support_pattern_ == SupportPattern::AUTO && options.support_density_ > 0.0
            ? std::max(4.0 * options.line_width_, options.line_width_ / options.support_density_)
            : 0.0;
    error = IndexMesh(view, stop, mesh, contactPitch, original);
    if (error.code_ != ErrorCode::NONE) {
        return error;
    }

    std::vector<Layer> layers;
    const StageContext context{view, options, stop, mesh.size_.z, layers};
    const auto         publish = [&](Stage completed) -> SliceError {
        try {
            if (pipeline.observer_) {
                pipeline.observer_(completed, layers);
            }
        } catch (const std::bad_alloc&) {
            return {ErrorCode::RESOURCE_LIMIT, "Stage observer exhausted memory."};
        } catch (...) {
            return {ErrorCode::HANDLER_FAILED, "Stage observer threw an exception."};
        }
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled after a slicing stage."};
        }
        return {};
    };
    auto stage = Dispatch(pipeline, Stage::PLAN_LAYERS, context);
    if (const auto* failure = std::get_if<SliceError>(&stage)) {
        return *failure;
    }
    if (std::get<StageAction>(stage) == StageAction::PASS) {
        error = PlanLayers(mesh, options, stop, layers);
        if (error.code_ != ErrorCode::NONE) {
            return error;
        }
    }
    error = CheckSchedule(mesh, options, layers);
    if (error.code_ == ErrorCode::NONE) {
        error = publish(Stage::PLAN_LAYERS);
    }
    if (error.code_ != ErrorCode::NONE) {
        return error;
    }

    // Only the planning pass may replace elevations. Capturing the schedule also guards
    // section-index access if a custom path handler changes the layer count.
    std::vector<glm::dvec3> schedule;
    if (!pipeline.handlers_.empty()) {
        schedule.reserve(layers.size());
        for (const auto& layer : layers) {
            schedule.emplace_back(layer.bottom_z_, layer.sample_z_, layer.top_z_);
        }
    }
    const auto scheduleMatches = [&] {
        return layers.size() == schedule.size() && std::equal(
                                                       layers.begin(),
                                                       layers.end(),
                                                       schedule.begin(),
                                                       [](const Layer& layer, const glm::dvec3& z) {
                                                           return layer.bottom_z_ == z.x &&
                                                                  layer.sample_z_ == z.y &&
                                                                  layer.top_z_ == z.z;
                                                       });
    };

    stage = Dispatch(pipeline, Stage::BUILD_CONTOURS, context);
    if (const auto* failure = std::get_if<SliceError>(&stage)) {
        return *failure;
    }
    const bool defaultContours = std::get<StageAction>(stage) == StageAction::PASS;
    if (!pipeline.handlers_.empty() && !scheduleMatches()) {
        return SliceError{ErrorCode::HANDLER_FAILED, "Contour pass modified the layer schedule."};
    }

    std::vector<EdgeIndex> sections(options.generate_toolpaths_ ? layers.size() : 0);
    const auto             origin = glm::dvec2(mesh.origin_);
    error                         = RunLayers(layers.size(), options, stop, [&](std::size_t i) {
        if (defaultContours) {
            auto status = SliceContours(mesh, stop, layers[i]);
            if (status.code_ != ErrorCode::NONE) {
                return status;
            }
        }
        EdgeIndex scratch;
        auto&     index = options.generate_toolpaths_ ? sections[i] : scratch;
        return IndexContours(layers[i], origin, stop, index);
    });
    if (error.code_ == ErrorCode::NONE) {
        error = publish(Stage::BUILD_CONTOURS);
    }
    if (error.code_ != ErrorCode::NONE) {
        return error;
    }
    if (!options.generate_toolpaths_) {
        return layers;
    }

    const auto pitch = [&](const Layer& layer) {
        const double height = layer.top_z_ - layer.bottom_z_;
        return options.line_width_ - height * (1.0 - std::numbers::pi / 4.0);
    };
    const auto walls = [&](std::size_t i) {
        return BuildWalls(sections[i], origin, options, pitch(layers[i]), stop, layers[i]);
    };
    const auto infill = [&](std::size_t i) {
        return HatchFill(sections, i, origin, options, pitch(layers[i]), stop, layers[i], layers);
    };

    // With no interceptors, run both local passes together to reuse hot geometry and workers.
    if (pipeline.handlers_.empty() && !pipeline.observer_) {
        error = RunLayers(layers.size(), options, stop, [&](std::size_t i) {
            const auto status = walls(i);
            return status.code_ == ErrorCode::NONE ? infill(i) : status;
        });
        if (error.code_ == ErrorCode::NONE && options.nearest_wall_start_) {
            error = PlaceWallStarts(layers, stop);
        }
        if (error.code_ == ErrorCode::NONE && options.generate_supports_) {
            error = BuildSupports(
                sections,
                origin,
                options,
                stop,
                layers,
                defaultContours ? std::span(mesh.tips_) : std::span<glm::dvec3>{},
                timing);
        }
    } else {
        // With interceptors, retain a barrier and caller-thread callbacks at every pass boundary.
        const auto execute = [&](Stage target, const auto& fallback) -> SliceError {
            const auto decision = Dispatch(pipeline, target, context);
            if (const auto* failure = std::get_if<SliceError>(&decision)) {
                return *failure;
            }
            if (!pipeline.handlers_.empty() && !scheduleMatches()) {
                return {ErrorCode::HANDLER_FAILED, "Path pass modified the layer schedule."};
            }
            const auto status = std::get<StageAction>(decision) == StageAction::HANDLED
                                    ? CheckPaths(layers, options, stop)
                                    : fallback();
            return status.code_ == ErrorCode::NONE ? publish(target) : status;
        };
        error = execute(
            Stage::BUILD_WALLS, [&] { return RunLayers(layers.size(), options, stop, walls); });
        if (error.code_ == ErrorCode::NONE) {
            error = execute(Stage::BUILD_INFILL, [&] {
                auto status = RunLayers(layers.size(), options, stop, infill);
                return status.code_ == ErrorCode::NONE && options.nearest_wall_start_
                           ? PlaceWallStarts(layers, stop)
                           : status;
            });
        }
        if (error.code_ == ErrorCode::NONE && options.generate_supports_) {
            error = execute(Stage::BUILD_SUPPORTS, [&] {
                return BuildSupports(
                    sections,
                    origin,
                    options,
                    stop,
                    layers,
                    defaultContours ? std::span(mesh.tips_) : std::span<glm::dvec3>{},
                    timing);
            });
        }
    }
    if (error.code_ != ErrorCode::NONE) {
        return error;
    }
    return layers;
}

/**
 * @brief Converts allocation and system failures into structured slicing errors.
 * @param timing Machine settings for the optional support timing comparison.
 * @param original Optional source mesh to retain.
 * @param mesh Indexed geometry borrowed by the job.
 * @param pipeline Options, interceptors, and optional cancellation.
 * @return Complete results or structured error information.
 */
SliceResult TrySlice(
    const MeshView&      mesh,
    const Pipeline&      pipeline,
    OriginalMesh*        original,
    const SupportTiming& timing) noexcept {
    try {
        return RunPipeline(mesh, pipeline, original, timing);
    } catch (const std::bad_alloc&) {
        return SliceError{ErrorCode::RESOURCE_LIMIT, "Unable to allocate slicing workspace."};
    } catch (const std::length_error&) {
        return SliceError{
            ErrorCode::RESOURCE_LIMIT, "Slicing workspace exceeds container capacity."};
    } catch (...) {
        return SliceError{ErrorCode::INTERNAL_ERROR, "Slicing could not complete."};
    }
}

}

/**
 * @brief Uses the export machine for balanced motion comparisons during slicing.
 * @param mesh Input triangles.
 * @param pipeline Process parameters and motion model.
 * @param options Actual output settings.
 * @return Complete layers or a structured failure.
 */
SliceResult Detail::SliceForGcode(
    const MeshView&     mesh,
    const Pipeline&     pipeline,
    const GcodeOptions& options) noexcept {
    return TrySlice(mesh, pipeline, nullptr, {options, pipeline.support_timing_.motion_});
}

/**
 * @brief Creates the complete reusable result from one validated mesh index and one slice.
 * @param mesh Borrowed mesh.
 * @param pipeline Process configuration.
 * @return Owned result or the first pipeline failure.
 */
std::variant<SlicedModel, SliceError> SliceModel(
    const MeshView& mesh,
    const Pipeline& pipeline) noexcept {
    SlicedModel model;
    auto        result = TrySlice(mesh, pipeline, &model.original_, pipeline.support_timing_);
    if (const auto* error = std::get_if<SliceError>(&result)) {
        return *error;
    }
    model.layers_ = std::get<std::vector<Layer>>(std::move(result));
    model.timing_ = pipeline.support_timing_;
    return model;
}

/**
 * @brief Runs the configured chain while retaining only the sliced layers.
 * @param mesh Borrowed triangulated input.
 * @param pipeline Options and stage configuration.
 * @return Complete layers or a structured failure.
 */
SliceResult Slice(const MeshView& mesh, const Pipeline& pipeline) noexcept {
    return TrySlice(mesh, pipeline, nullptr, pipeline.support_timing_);
}

/**
 * @brief Slices a closed set of positioned triangles through the same indexed kernel.
 * @param triangles Borrowed triangular faces in model coordinates.
 * @param pipeline Options, interceptors, and cancellation.
 * @return Complete layers or a structured failure.
 */
SliceResult Slice(std::span<const Triangle> triangles, const Pipeline& pipeline) noexcept {
    return Slice(MeshView{.faces_ = triangles}, pipeline);
}

}

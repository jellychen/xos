/**
 * @file
 * @brief Dispatches the configurable slicing chain and manages worker lifetimes.
 */

#include "printer-slicer.h"

#include "passes/contours/slice-contours.h"
#include "geometry/edge-index.h"
#include "geometry/path-widths.h"
#include "mesh/mesh-index.h"
#include "passes/layer-plan/plan-layers.h"
#include "passes/infill/hatch-fill.h"
#include "passes/walls/offset-walls.h"
#include "passes/supports/build-supports.h"

#include <atomic>
#include <cmath>
#include <numbers>
#include <system_error>

#if !defined(__wasi__) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
#include <thread>
#define PRINTER_SLICER_HAS_THREADS
#endif

namespace XOS::PrinterSlicer {

namespace {

using namespace Detail;

/**
 * @brief Validates configuration before the job allocates workspace.
 * @param options Built-in slicing controls.
 * @return Failure or NONE.
 */
SliceError CheckOptions(const SliceOptions& options) noexcept {
    const double height = options.layer_height_;
    const double width  = options.line_width_;
    if (!(height >= 0.01 && height <= 5.0) || !(width >= 0.02 && width <= 10.0) ||
        !(options.first_layer_height_ >= 0 && options.first_layer_height_ <= 5.0) ||
        !(options.minimum_layer_height_ >= 0.01 && options.minimum_layer_height_ <= 5.0) ||
        !(options.cusp_tolerance_ >= 0 && options.cusp_tolerance_ <= 5.0) ||
        (options.cusp_tolerance_ > 0.0 && options.minimum_layer_height_ > height) ||
        (options.generate_toolpaths_ && (height > width || options.first_layer_height_ > width)) ||
        !(options.infill_density_ >= 0 && options.infill_density_ <= 1.0) ||
        !(options.bridge_anchor_mm_ >= 0.0 && options.bridge_anchor_mm_ <= 1e6) ||
        !(options.cavity_bridge_span_mm_ >= 0.0 && options.cavity_bridge_span_mm_ <= 1e6) ||
        !std::isfinite(options.infill_angle_) ||
        !(options.support_angle_ >= 5.0 && options.support_angle_ <= 89.0) ||
        !(options.support_xy_gap_ >= 0.0 && options.support_xy_gap_ <= 10.0) ||
        !(options.support_z_gap_ >= 0.0 && options.support_z_gap_ <= 10.0) ||
        !(options.support_density_ >= 0.0 && options.support_density_ <= 1.0) ||
        options.support_pattern_ < SupportPattern::LINES ||
        options.support_pattern_ > SupportPattern::AUTO ||
        options.support_placement_ < SupportPlacement::BUILD_PLATE ||
        options.support_placement_ > SupportPlacement::EVERYWHERE ||
        options.support_interface_layers_ > 32 || options.wall_count_ > 64 ||
        options.top_layers_ > 64 || options.bottom_layers_ > 64 || options.max_layers_ == 0 ||
        options.max_layers_ > 1000000 || options.max_paths_per_layer_ == 0 ||
        options.max_paths_per_layer_ > 1000000 || options.max_support_search_steps_ == 0 ||
        options.workers_ > 256) {
        return {ErrorCode::INVALID_OPTIONS, "One or more slicing options are out of range."};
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
    if (options.tree_mechanics_) {
        const auto& mechanics = *options.tree_mechanics_;
        if ((options.support_pattern_ != SupportPattern::TREE &&
             options.support_pattern_ != SupportPattern::AUTO) ||
            !(mechanics.modulus_mpa_ > 0.0 && mechanics.modulus_mpa_ <= 1e6) ||
            !(mechanics.allowable_stress_mpa_ > 0.0 && mechanics.allowable_stress_mpa_ <= 1e4) ||
            !(mechanics.axial_load_per_tip_n_ >= 0.0 && mechanics.axial_load_per_tip_n_ <= 1e4) ||
            !(mechanics.lateral_load_per_tip_n_ >= 0.0 &&
              mechanics.lateral_load_per_tip_n_ <= 1e4) ||
            (mechanics.axial_load_per_tip_n_ == 0.0 && mechanics.lateral_load_per_tip_n_ == 0.0) ||
            !(mechanics.effective_length_factor_ >= 1.0 &&
              mechanics.effective_length_factor_ <= 10.0) ||
            !(mechanics.safety_factor_ >= 1.0 && mechanics.safety_factor_ <= 10.0) ||
            !(mechanics.maximum_radius_mm_ >= width * 1.2 &&
              mechanics.maximum_radius_mm_ <= 25.0)) {
            return {
                ErrorCode::INVALID_OPTIONS, "Invalid calibrated support material or load options."};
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
RunLayers(std::size_t count, const SliceOptions& options, std::stop_token stop, const Work& run) {
    std::vector<SliceError>  failures(count);
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> firstFailed{count};

    const auto worker = [&] {
        while (!stop.stop_requested()) {
            const auto i = next.fetch_add(1, std::memory_order_relaxed);
            if (i >= firstFailed.load(std::memory_order_relaxed)) {
                return;
            }
            try {
                failures[i] = run(i);
            } catch (const std::bad_alloc&) {
                failures[i] = {ErrorCode::RESOURCE_LIMIT, "Worker exhausted memory."};
            } catch (...) {
                failures[i] = {ErrorCode::INTERNAL_ERROR, "Worker could not complete the layer."};
            }
            if (failures[i].code_ != ErrorCode::NONE) {
                auto first = firstFailed.load(std::memory_order_relaxed);
                while (first > i &&
                       !firstFailed.compare_exchange_weak(first, i, std::memory_order_relaxed)) {
                }
                return;
            }
        }
    };

#if defined(PRINTER_SLICER_HAS_THREADS)
    {
        // Use only one worker per few layers in automatic mode to amortize launch cost.
        const auto                hardware = std::max(1u, std::thread::hardware_concurrency());
        const auto                workers  = options.workers_ == 0
                                                 ? std::min<std::size_t>(hardware, (count + 3) / 4)
                                                 : std::min(options.workers_, count);
        std::vector<std::jthread> pool;
        if (workers > 1) {
            pool.reserve(workers - 1);
            for (std::size_t i = 1; i < workers; ++i) {
                try {
                    pool.emplace_back(worker);
                } catch (const std::system_error&) {
                    // Existing workers and the calling thread can still finish the queue.
                    break;
                }
            }
        }
        worker();
    }
#else
    static_cast<void>(options);
    worker();
#endif

    if (stop.stop_requested()) {
        return {ErrorCode::CANCELLED, "Cancelled while processing layers."};
    }
    const auto failed = firstFailed.load(std::memory_order_relaxed);
    if (failed < count) {
        auto error   = failures[failed];
        error.index_ = failed;
        return error;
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
SliceError CheckPaths(
    const std::vector<Layer>& layers,
    const SliceOptions&       options,
    std::stop_token           stop) noexcept {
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
 * @brief Runs mesh validation and each enabled stage on private job data.
 * @param view Borrowed input mesh.
 * @param pipeline Stage and worker configuration.
 * @return The complete job output or its first failure.
 */
SliceResult RunPipeline(const MeshView& view, const Pipeline& pipeline) {
    const auto& options = pipeline.options_;
    const auto  stop    = pipeline.stop_;
    auto        error   = CheckOptions(options);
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
    error = IndexMesh(view, stop, mesh, contactPitch);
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
        return HatchFill(
            sections,
            i,
            origin,
            options,
            pitch(layers[i]),
            stop,
            layers[i],
            i ? &layers[i - 1] : nullptr);
    };

    // With no interceptors, run both local passes together to reuse hot geometry and workers.
    if (pipeline.handlers_.empty() && !pipeline.observer_) {
        error = RunLayers(layers.size(), options, stop, [&](std::size_t i) {
            const auto status = walls(i);
            return status.code_ == ErrorCode::NONE ? infill(i) : status;
        });
        if (error.code_ == ErrorCode::NONE && options.generate_supports_) {
            error = BuildSupports(
                sections,
                origin,
                options,
                stop,
                layers,
                defaultContours ? std::span(mesh.tips_) : std::span<glm::dvec3>{});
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
                return RunLayers(layers.size(), options, stop, infill);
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
                    defaultContours ? std::span(mesh.tips_) : std::span<glm::dvec3>{});
            });
        }
    }
    if (error.code_ != ErrorCode::NONE) {
        return error;
    }
    return layers;
}

}

/**
 * @brief Slices the model through the configured chain without exposing partially written output.
 * @param mesh Indexed geometry borrowed by the job.
 * @param pipeline Options, interceptors, and optional cancellation.
 * @return Complete results or structured error information.
 */
SliceResult Slice(const MeshView& mesh, const Pipeline& pipeline) noexcept {
    try {
        return RunPipeline(mesh, pipeline);
    } catch (const std::bad_alloc&) {
        return SliceError{ErrorCode::RESOURCE_LIMIT, "Unable to allocate slicing workspace."};
    } catch (const std::length_error&) {
        return SliceError{
            ErrorCode::RESOURCE_LIMIT, "Slicing workspace exceeds container capacity."};
    } catch (...) {
        return SliceError{ErrorCode::INTERNAL_ERROR, "Slicing could not complete."};
    }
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

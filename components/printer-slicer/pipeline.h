/**
 * @file
 * @brief Defines a configurable chain of responsibility for slicing.
 */

#ifndef PRINTER_SLICER_PIPELINE_H
#define PRINTER_SLICER_PIPELINE_H

#include "layer.h"
#include "mesh-view.h"
#include "printer-profile.h"
#include "slice-error.h"
#include "slice-options.h"
#include "support-timing.h"
#include "stop-token.h"

#include <functional>
#include <utility>
#include <variant>
#include <vector>

namespace XOS::PrinterSlicer {

/**
 * @brief Identifies a replaceable processing stage.
 */
enum class Stage {
    /**
     * @brief Populate contiguous deposition and sample heights.
     */
    PLAN_LAYERS,
    /**
     * @brief Populate layer rings from the mesh at each sample height.
     */
    BUILD_CONTOURS,
    /**
     * @brief Generate the wall extrusion passes.
     */
    BUILD_WALLS,
    /**
     * @brief Append the solid and sparse infill paths.
     */
    BUILD_INFILL,
    /**
     * @brief Append support paths when support generation is enabled.
     */
    BUILD_SUPPORTS,
};

/**
 * @brief Directs how the chain processes an intercepted stage.
 */
enum class StageAction {
    /**
     * @brief Try the next handler or the built-in stage. Leave the job unchanged.
     */
    PASS,
    /**
     * @brief Accept this replacement and proceed to the next stage.
     */
    HANDLED,
};

/**
 * @brief Borrows job state during a handler call on the calling thread.
 */
struct StageContext {
    /**
     * @brief Original indexed mesh in the input coordinate system.
     */
    const MeshView& mesh_;
    /**
     * @brief Immutable job settings.
     */
    const SliceOptions& options_;
    /**
     * @brief Cooperative cancellation token.
     */
    StopToken stop_;
    /**
     * @brief Height of referenced mesh vertices after bed placement, in millimeters.
     */
    double model_height_;
    /**
     * @brief Job output. Modify only the fields owned by the intercepted stage.
     */
    std::vector<Layer>& layers_;
};

/**
 * @brief Returns pass-through, successful replacement, or an explicit failure.
 */
using StageResult = std::variant<StageAction, SliceError>;

/**
 * @brief Handles a stage or passes it through without modifying any data.
 * @details Invoked in registration order. A handler may delegate by returning PASS.
 */
using StageHandler = std::function<StageResult(Stage, const StageContext&)>;

/**
 * @brief Handles one named pass registered through Pipeline::AddHandler.
 */
using PassHandler = std::function<StageResult(const StageContext&)>;

/**
 * @brief Receives a read-only view after a completed stage on the calling thread.
 * @details The layer view is valid only during this call.
 */
using StageObserver = std::function<void(Stage, std::span<const Layer>)>;

/**
 * @brief Configures the built-in defaults, interceptors, and cancellation for a slice.
 */
class Pipeline {
public:

    /**
     * @brief Parameters used by built-in and custom stages.
     */
    SliceOptions options_;

    /**
     * @brief Applies a reusable nozzle, layer, material and machine configuration.
     * @param profile Numeric settings to copy. Caller retains the optional identity labels.
     * @return NONE or a validation error without modifying the pipeline.
     */
    [[nodiscard]] SliceError SetPrinterProfile(const PrinterProfile& profile) noexcept;

    /**
     * @brief Enables or disables the support pass while preserving its configuration and edits.
     * @param enabled Run support generation on subsequent toolpath slices.
     */
    void SetSupportsEnabled(bool enabled) noexcept {
        options_.generate_supports_ = enabled;
    }

    /**
     * @brief Reads the configured support switch.
     * @return True when support generation is requested.
     */
    [[nodiscard]] bool SupportsEnabled() const noexcept {
        return options_.generate_supports_;
    }

    /**
     * @brief Enables mixed regional support planning with the current process settings.
     */
    void UseAutomaticSupports() noexcept {
        options_.support_pattern_ = SupportPattern::AUTO;
        SetSupportsEnabled(true);
    }

    /**
     * @brief Switches mechanical sizing independently of support generation and saved calibration.
     * @param enabled Require the mechanical solver on the next support job, or use geometric
     * sizing.
     */
    void SetSupportPhysicsEnabled(bool enabled) noexcept {
        options_.support_physics_ =
            enabled ? SupportPhysicsMode::ENABLED : SupportPhysicsMode::DISABLED;
    }

    /**
     * @brief Reads the requested mechanical sizing state independently of the support generation
     * switch.
     * @return True when explicitly enabled or when the automatic mode has a calibration.
     */
    [[nodiscard]] bool SupportPhysicsEnabled() const noexcept {
        return options_.support_physics_ == SupportPhysicsMode::ENABLED ||
               options_.ActiveSupportMechanics();
    }

    /**
     * @brief Applies a reusable support process profile while retaining this job's contact edits.
     * @param profile Support settings copied into the built-in options.
     */
    void SetSupportProfile(const SupportProfile& profile) noexcept {
        options_.generate_supports_        = profile.enabled_;
        options_.support_pattern_          = profile.pattern_;
        options_.support_placement_        = profile.placement_;
        options_.support_interface_layers_ = profile.interface_layers_;
        options_.support_angle_            = profile.overhang_angle_deg_;
        options_.support_xy_gap_           = profile.xy_gap_mm_;
        options_.support_z_gap_            = profile.z_gap_mm_;
        options_.support_density_          = profile.density_;
        options_.tree_mechanics_           = profile.mechanics_;
        options_.support_physics_          = profile.physics_;
    }

    /**
     * @brief Captures the effective support parameters, including direct option overrides.
     * @return Independent profile that can be reused for another job.
     */
    [[nodiscard]] SupportProfile GetSupportProfile() const noexcept {
        return {
            .enabled_            = options_.generate_supports_,
            .pattern_            = options_.support_pattern_,
            .placement_          = options_.support_placement_,
            .interface_layers_   = options_.support_interface_layers_,
            .overhang_angle_deg_ = options_.support_angle_,
            .xy_gap_mm_          = options_.support_xy_gap_,
            .z_gap_mm_           = options_.support_z_gap_,
            .density_            = options_.support_density_,
            .mechanics_          = options_.tree_mechanics_,
            .physics_            = options_.support_physics_};
    }

    /**
     * @brief Ordered interceptors. The first handler that takes responsibility ends the search.
     */
    std::vector<StageHandler> handlers_;

    /**
     * @brief Optional notification after each enabled stage successfully completes.
     */
    StageObserver observer_;

    /**
     * @brief Appends a handler for one named pass to the responsibility chain.
     * @param stage Pass for which to run the handler.
     * @param handler Callable transferred to the pipeline.
     * @throws std::bad_alloc If the pipeline cannot allocate handler storage.
     */
    void AddHandler(Stage stage, PassHandler&& handler) {
        handlers_.emplace_back(
            [stage, pass = std::move(handler)](
                Stage current, const StageContext& context) -> StageResult {
                if (stage == current && pass) {
                    return pass(context);
                }
                return StageAction::PASS;
            });
    }

    /**
     * @brief Optional job cancellation request, checked throughout the built-in stages.
     */
    StopToken stop_;
    /**
     * @brief Active machine settings for balanced support timing and default G-code export.
     */
    SupportTiming support_timing_{};
};

}

#endif

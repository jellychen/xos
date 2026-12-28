/**
 * @file backend.cc
 * @brief Checks exchanged solids and rejects mismatched provenance or discrete meshes.
 * @details C++20 adaptation of SolidCraft backend exchange. See solid/NOTICE.
 */

#include "backend.h"

#include "solid/curve/plane-section.h"
#include "solid/held/held-kernel.h"

#include <algorithm>
#include <array>
#include <utility>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Binds optional ancestry to its owning native snapshot before publishing it.
 * @param form Borrowed backend value.
 * @param history Optional one-step split provenance.
 * @return Borrowed solid for this call, or null for an unsupported form or stale indices.
 */
const HeldBody* Checked(const Backend::Form& form, const SplitRecord* history) {
    const auto* body = std::get_if<HeldBody>(&form);
    if (!body || !body->Native()) {
        return nullptr;
    }
    if (!history) {
        return body;
    }
    /*
     * Index ranges alone cannot distinguish a different edit with the same counts.
     * SplitRecord and HeldBody retain shared immutable boundary identity.
     */
    const auto& shell = body->Native().Shell();
    if (!history->source_ || !history->result_.body_ || &history->result_.body_.Shell() != &shell ||
        history->faces_.size() != shell.faces_.size() ||
        history->edges_.size() != shell.edges_.size()) {
        return nullptr;
    }
    const auto& source = history->source_.Shell();
    for (const auto& face : history->faces_) {
        if (face.source_ >= source.faces_.size()) {
            return nullptr;
        }
    }
    for (const auto& edge : history->edges_) {
        if (edge && *edge >= source.edges_.size()) {
            return nullptr;
        }
    }
    return body;
}

}

/**
 * @brief Distinguishes direct primitive entry points from partially supported families.
 * @param operation Canonical, case-sensitive operation name.
 * @return Coverage for local dispatch without claiming the original engine's full domain.
 */
BackendSupport Backend::Supports(std::string_view operation) noexcept {
    if (operation == "box" || operation == "cylinder") {
        return BackendSupport::YES;
    }
    /*
     * The surface torus is not a closed solid constructor. Wedge and mesh fitting
     * likewise have no native operation that covers this backend contract.
     */
    constexpr std::string_view kPartial[] = {
        "sphere",   "extrude",    "revolve",      "boolean",        "fillet",       "chamfer",
        "shell",    "thicken",    "offset_faces", "transform_face", "draft",        "split",
        "sweep",    "loft",       "exchange",     "points",         "query",        "planar",
        "hatch",    "projection", "affine",       "curves",         "developables", "threads",
        "dxf",      "sections",   "tessellate",   "runtime",        "profiles",     "control_nets",
        "assemble", "datum",      "measure"};
    return std::ranges::find(kPartial, operation) != std::end(kPartial) ? BackendSupport::SOME
                                                                        : BackendSupport::NO;
}

/**
 * @brief Runs the native record validator and retains its checked result.
 * @param record Detached source record.
 * @return A retained body or no value if reconstruction failed.
 */
std::optional<Backend::Form> Backend::Import(const BodyRecord& record) {
    auto imported = HeldKernel::Import(record);
    if (!imported) {
        return {};
    }
    return Form{std::move(imported->body_)};
}

/**
 * @brief Returns detached canonical incidence with original vertex tolerances.
 * @param form Borrowed value to export.
 * @param history Optional split provenance belonging to this snapshot.
 * @return An owned record or no value if the form cannot be exported.
 */
std::optional<BackendExport<BodyRecord>> Backend::Export(
    const Form&                        form,
    std::shared_ptr<const SplitRecord> history) {
    const auto* body = Checked(form, history.get());
    if (!body) {
        return {};
    }
    return BackendExport<BodyRecord>{body->Export(), std::move(history)};
}

/**
 * @brief Restores native vertex budgets before performing the complete reconstruction.
 * @param shell Exact single shell in producer order.
 * @return A checked retained solid, or no value on refusal.
 */
std::optional<Backend::Form> Backend::ImportExact(const Boundary& shell) {
    /*
     * A sewn shell records its own spatial uncertainty. Ordinary exact shells
     * use the native unplaced zone and need no fitted display geometry.
     */
    BodyRecord record{shell, {}, 0.};
    if (shell.seams_ && !shell.seams_->Radii().empty()) {
        const auto radii = shell.seams_->Radii();
        record.vertex_tolerances_.assign(radii.begin(), radii.end());
    } else {
        record.vertex_tolerances_.assign(shell.vertices_.size(), 2. * ZoneTolerance());
    }
    return Import(record);
}

/**
 * @brief Retains the analytic supports while detaching editable shell arrays.
 * @param form Borrowed local value.
 * @param history Optional split provenance belonging to the solid.
 * @return An owned exact boundary or no value for mesh and stale histories.
 */
std::optional<BackendExport<Boundary>> Backend::ExportExact(
    const Form&                        form,
    std::shared_ptr<const SplitRecord> history) {
    const auto* body = Checked(form, history.get());
    if (!body) {
        return {};
    }
    return BackendExport<Boundary>{body->Native().Shell(), std::move(history)};
}

}

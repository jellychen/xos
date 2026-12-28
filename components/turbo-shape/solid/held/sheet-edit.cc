/**
 * @file sheet-edit.cc
 * @brief Separates, copies, turns and joins exact faces without mutating the source.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#include "held-kernel.h"
#include "planar-stitch.h"

#include <cmath>

namespace XOS::TS::Solid {

namespace {
using Faces = std::vector<std::pair<std::uint32_t, bool>>;

/**
 * @brief Deduplicates local selections while preserving the first occurrence.
 * @param view Source numbering.
 * @param faces Requested local indices.
 * @param all Whether an empty list selects the entire domain.
 * @return Source identifiers and reversal flags or no value for an invalid index.
 */
std::optional<Faces> Chosen(SheetView view, std::span<const std::size_t> faces, bool all) {
    const auto count = view.Size();
    if (!count || (faces.empty() && !all)) {
        return {};
    }
    Faces out;
    if (faces.empty()) {
        out.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            out.push_back(*view.Face(i));
        }
        return out;
    }

    std::vector<unsigned char> seen(count);
    out.reserve(std::min(count, faces.size()));
    for (const auto id : faces) {
        if (id >= count) {
            return {};
        }
        if (!seen[id]) {
            seen[id] = 1;
            out.push_back(*view.Face(id));
        }
    }
    return out;
}

/**
 * @brief Drops selected faces and preserves every surviving relative orientation.
 * @param view Source solid or sheet.
 * @param faces Nonempty local identifiers to remove.
 * @return Remaining source references or no value on an invalid edit.
 */
std::optional<Faces> Remaining(SheetView view, std::span<const std::size_t> faces) {
    if (faces.empty()) {
        return {};
    }
    const auto                 count = view.Size();
    std::vector<unsigned char> marked(count);
    for (const auto id : faces) {
        if (id >= count) {
            return {};
        }
        marked[id] = 1;
    }
    Faces out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!marked[i]) {
            out.push_back(*view.Face(i));
        }
    }
    if (out.empty()) {
        return {};
    }
    return out;
}

/**
 * @brief Matches coincident uses by original identity, without approximate spatial welding.
 * @param sheets Detached parts.
 * @param rest Optional remainder from a separation.
 * @param tolerance Requested sewing tolerance.
 * @return Outward faces of one owner or no result for incompatible inputs.
 */
std::optional<Faces>
Joined(std::span<const HeldSheet> sheets, const HeldSheet* rest, double tolerance) {
    if (sheets.empty() || !std::isfinite(tolerance)) {
        return {};
    }
    const auto& body = sheets.front().Source().Native();
    if (!body) {
        return {};
    }
    const auto& shell = body.Shell();
    Faces       out;
    const auto  append = [&](const HeldSheet& sheet) {
        const auto ids = sheet.Incidence().Faces().Ids();
        if (ids.empty() || &sheet.Source().Native().Shell() != &shell ||
            ids.size() > shell.faces_.size() - out.size()) {
            return false;
        }
        for (const auto id : ids) {
            out.emplace_back(std::uint32_t(id), false);
        }
        return true;
    };
    for (const auto& sheet : sheets) {
        if (!append(sheet)) {
            return {};
        }
    }
    if (rest && !append(*rest)) {
        return {};
    }
    return out;
}
}

/**
 * @brief Copies faces picked by display triangle corners and centers.
 * @param body Solid or retained sheet.
 * @param at Nonempty world picks.
 * @return Checked copy or no value when the selection cannot be resolved.
 */
std::optional<HeldSheet> HeldKernel::CopyFaces(SheetView body, std::span<const glm::dvec3> at) {
    if (at.empty()) {
        return {};
    }
    const auto ids = body.Pick(at, true);
    return ids ? CopyFacesByIndex(body, *ids) : std::nullopt;
}

/**
 * @brief Copies faces in first occurrence order.
 * @param body Solid or retained sheet.
 * @param faces Nonempty local face indices.
 * @return Exact subset or no value for missing or pinched faces.
 */
std::optional<HeldSheet> HeldKernel::CopyFacesByIndex(
    SheetView                    body,
    std::span<const std::size_t> faces) {
    const auto picks = Chosen(body, faces, false);
    return picks ? HeldSheet::Build(body.Source(), *picks) : std::nullopt;
}

/**
 * @brief Deletes faces and their unused edges and vertices, leaving free rims.
 * @param body Solid or retained sheet.
 * @param faces Local indices to remove.
 * @return Remaining faces or no value for an empty edit or invalid remainder.
 */
std::optional<HeldSheet> HeldKernel::RemoveFaces(
    SheetView                    body,
    std::span<const std::size_t> faces) {
    const auto picks = Remaining(body, faces);
    return picks ? HeldSheet::Build(body.Source(), *picks) : std::nullopt;
}

/**
 * @brief Flips selected sheet components without changing their parameterization.
 * @param sheet Open or closed face selection.
 * @param at World picks or all faces when empty.
 * @return Reoriented selection or no value if adjacent faces would disagree.
 */
std::optional<HeldSheet> HeldKernel::ReverseFaces(
    const HeldSheet&            sheet,
    std::span<const glm::dvec3> at) {
    const auto ids = SheetView(sheet).Pick(at, false);
    return ids ? ReverseFacesByIndex(sheet, *ids) : std::nullopt;
}

/**
 * @brief Reverses complete components selected by local face indices.
 * @param sheet Retained selection.
 * @param faces Local indices, empty for all faces.
 * @return Reoriented selection or no value on an inconsistent shared edge.
 */
std::optional<HeldSheet> HeldKernel::ReverseFacesByIndex(
    const HeldSheet&             sheet,
    std::span<const std::size_t> faces) {
    return sheet.Flip(faces);
}

/**
 * @brief Detaches each picked face into a separate sheet.
 * @param body Solid or retained sheet.
 * @param at World picks or all faces when empty.
 * @return Detached faces and optional remainder, or no value if any part is invalid.
 */
std::optional<SheetParts> HeldKernel::Unstitch(SheetView body, std::span<const glm::dvec3> at) {
    const auto ids = body.Pick(at, false);
    return ids ? UnstitchFaces(body, *ids) : std::nullopt;
}

/**
 * @brief Separates each chosen face while retaining all source references.
 * @param body Solid or retained sheet.
 * @param faces Local indices, empty for all faces.
 * @return Detached faces and optional remainder, absent for an invalid selection.
 */
std::optional<SheetParts> HeldKernel::UnstitchFaces(
    SheetView                    body,
    std::span<const std::size_t> faces) {
    if (body.Size() < 2) {
        return {};
    }
    auto picks = Chosen(body, faces, true);
    if (!picks) {
        return {};
    }
    SheetParts out;
    out.pieces_.reserve(picks->size());
    for (const auto& pick : *picks) {
        auto part = HeldSheet::Build(body.Source(), std::span(&pick, 1));
        if (!part) {
            return {};
        }
        out.pieces_.push_back(std::move(*part));
    }
    if (picks->size() < body.Size()) {
        out.rest_ = RemoveFaces(body, faces);
        if (!out.rest_) {
            return {};
        }
    }
    return out;
}

/**
 * @brief Rejoins shared faces or sews independent planar pieces into one closed solid.
 * @param sheets Face selections from one or several immutable sources.
 * @param tolerance First pass distance. Nonpositive values select the default.
 * @return Checked assembly. Mixed sources require a connected closed planar shell.
 */
std::optional<HeldSheet> HeldKernel::Stitch(std::span<const HeldSheet> sheets, double tolerance) {
    if (sheets.empty() || !std::isfinite(tolerance) || !sheets.front().Source().Native()) {
        return {};
    }
    const auto& source = sheets.front().Source().Native().Shell();
    for (const auto& sheet : sheets) {
        if (!sheet.Source().Native()) {
            return {};
        }
        if (&sheet.Source().Native().Shell() != &source) {
            const auto solid = Hold(Detail::StitchPlanes(sheets, tolerance));
            if (!solid) {
                return {};
            }
            const auto all = Chosen(*solid, {}, true);
            return all ? HeldSheet::Build(*solid, *all) : std::nullopt;
        }
    }

    const auto picks = Joined(sheets, nullptr, tolerance);
    return picks ? HeldSheet::Build(sheets.front().Source(), *picks) : std::nullopt;
}

/**
 * @brief Rejoins all detached faces and the retained remainder by shared source edges.
 * @param parts Result of a separation.
 * @param tolerance Finite sewing tolerance for coincident source edges.
 * @return Checked assembly or no value for overlap, mixed owners or a pinch.
 */
std::optional<HeldSheet> HeldKernel::Stitch(const SheetParts& parts, double tolerance) {
    const auto picks = Joined(parts.pieces_, parts.rest_ ? &*parts.rest_ : nullptr, tolerance);
    return picks ? HeldSheet::Build(parts.pieces_.front().Source(), *picks) : std::nullopt;
}

}

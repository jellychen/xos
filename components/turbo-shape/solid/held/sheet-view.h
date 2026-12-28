/**
 * @file sheet-view.h
 * @brief Borrows either a complete solid or its retained face selection for a sheet algorithm.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_SHEET_VIEW_H
#define TS_SOLID_HELD_SHEET_VIEW_H

#include "held-sheet.h"

namespace XOS::TS::Solid {

/**
 * @brief Read-only face domain for nonmutating selections. The owner must outlive the view.
 */
class SheetView {
public:

    /**
     * @brief Selects a complete boundary in native face order.
     * @param body Retained owner.
     */
    SheetView(const HeldBody& body) noexcept : source_(body) {
    }

    /**
     * @brief Selects an existing sheet in its own local numbering.
     * @param sheet Retained selection.
     */
    SheetView(const HeldSheet& sheet) noexcept : source_(sheet.Source()), sheet_(&sheet) {
    }

    /**
     * @brief Prevents a reference to a temporary owner.
     * @param body Temporary solid.
     */
    SheetView(const HeldBody&& body) = delete;

    /**
     * @brief Prevents a reference to a temporary selection.
     * @param sheet Temporary selection.
     */
    SheetView(const HeldSheet&& sheet) = delete;

    /**
     * @brief Borrows the underlying immutable geometry.
     * @return Source snapshot.
     */
    [[nodiscard]] const HeldBody& Source() const noexcept {
        return source_;
    }

    /**
     * @brief Counts only available faces.
     * @return Size of the local face domain.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return sheet_ ? sheet_->Incidence().Faces().Ids().size()
                      : source_.Native().Shell().faces_.size();
    }

    /**
     * @brief Maps one valid local index to a source identifier and relative orientation.
     * @param face Index below Size().
     * @return Face reference in the original solid or no value outside the domain.
     */
    [[nodiscard]] std::optional<std::pair<std::uint32_t, bool>> Face(
        std::size_t face) const noexcept {
        if (face >= Size()) {
            return {};
        }
        if (!sheet_) {
            return std::pair{std::uint32_t(face), false};
        }
        return std::pair{
            std::uint32_t(sheet_->Incidence().Faces().Ids()[face]), *sheet_->Reversed(face)};
    }

    /**
     * @brief Picks from only the visible faces of this selection.
     * @param points Finite world coordinates.
     * @param display Whether to use display samples without attempting exact projection.
     * @return Local indices in point order or no value on invalid input.
     */
    [[nodiscard]] std::optional<std::vector<std::size_t>> Pick(
        std::span<const glm::dvec3> points,
        bool                        display) const;

    /**
     * @brief Resolves a source edge id to this view's local numbering.
     * @param edge Edge in the original solid.
     * @return Local edge id if the view contains the edge.
     */
    [[nodiscard]] std::optional<std::uint32_t> EdgeIndex(std::uint32_t edge) const noexcept {
        if (!sheet_) {
            if (edge >= source_.Native().Shell().edges_.size()) {
                return {};
            }
            return edge;
        }
        return sheet_->Incidence().Edges().Index(edge);
    }

private:

    friend class HeldKernel;

    /**
     * @brief Owning geometry shared by the input faces.
     */
    const HeldBody& source_;

    /**
     * @brief Optional restriction to an existing open shell.
     */
    const HeldSheet* sheet_ = nullptr;
};

}

#endif

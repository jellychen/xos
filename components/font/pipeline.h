/**
 * @file pipeline.h
 * @brief Configures and reuses the text, planar fill and solid stages independently.
 */

#ifndef XOS_FONT_PIPELINE_H
#define XOS_FONT_PIPELINE_H

#include "font.h"

#include <string>

namespace XOS::Font {
namespace Detail {
struct Profile;
}

/**
 * @brief Selects the transition between both caps and the side wall.
 */
enum class Bevel {
    /**
     * @brief Keep a square rim.
     */
    NONE,

    /**
     * @brief Cut a single straight facet across each rim.
     */
    CHAMFER,

    /**
     * @brief Sample a quarter circle between wall and cap.
     */
    ROUND
};

/**
 * @brief Stateful builder for a single UTF-8 run, initially empty with extrusion enabled.
 * @details Use one pipeline per editing thread. Copies share immutable completed stages.
 * Returned meshes remain valid after any edit or destruction of the builder.
 * @code
 * Pipeline pipeline(face, "B8", 24);
 * auto mesh = pipeline.SetExtrusion(true, 3).SetBevel(Bevel::ROUND, 0.5).GetMesh();
 * @endcode
 */
class Pipeline final {
public:

    /**
     * @brief Create an unconfigured builder with automatic sampling.
     */
    Pipeline() = default;

    /**
     * @brief Set the initial face, text and scale without evaluating geometry.
     * @param font Retained face or nullptr for deferred selection.
     * @param text UTF-8 run copied during construction.
     * @param size Model units per em.
     * @throws std::bad_alloc If the text cannot be allocated.
     * @throws std::length_error If the run exceeds string capacity.
     */
    Pipeline(FontHandle font, std::string_view text, double size = kDefaultSize);

    /**
     * @brief Retain an immutable face, or clear the selection with nullptr.
     * @param font Shared font handle.
     * @return This builder.
     */
    Pipeline& SetFont(FontHandle font) noexcept;

    /**
     * @brief Store a horizontal run in drawing order.
     * @param text UTF-8 bytes copied on change.
     * @return This builder.
     * @throws std::bad_alloc If the text cannot be stored.
     * @throws std::length_error If the run exceeds string capacity.
     */
    Pipeline& SetText(std::string_view text);

    /**
     * @brief Set the scale used for glyphs and horizontal advances.
     * @param size Positive finite model units per em.
     * @return This builder.
     */
    Pipeline& SetSize(double size) noexcept;

    /**
     * @brief Use one chord error target for automatic curve and rim sampling.
     * @param error Model-space deviation, zero for a scale-relative target.
     * @return This builder. The maximum curve count still takes precedence.
     */
    Pipeline& SetTolerance(double error) noexcept;

    /**
     * @brief Choose curvature-based or uniform path sampling.
     * @param segments Zero for automatic sampling, otherwise 1 to 16 per Bézier.
     * @return This builder.
     */
    Pipeline& SetCurveSegments(unsigned segments) noexcept;

    /**
     * @brief Cap the chord count of each quadratic and cubic in either sampling mode.
     * @param maximum From 1 to 16. Lines always contribute a single edge.
     * @return This builder.
     */
    Pipeline& SetMaxCurveSegments(unsigned maximum) noexcept;

    /**
     * @brief Switch to adaptive sampling with an angular stopping criterion.
     * @param radians Maximum control polygon turn in radians, zero for automatic chord error.
     * @return This builder.
     */
    Pipeline& SetCurvatureThreshold(double radians) noexcept;

    /**
     * @brief Round planar corners before constructing either output mode.
     * @param radius Nonnegative opening radius in model units, zero to disable.
     * @return This builder.
     */
    Pipeline& SetCornerRadius(double radius) noexcept;

    /**
     * @brief Toggle flat output without losing the current thickness or rim.
     * @param enabled True to produce a closed solid.
     * @return This builder.
     */
    Pipeline& SetExtrusion(bool enabled) noexcept;

    /**
     * @brief Choose a closed solid or a single positive-Z planar fill.
     * @param enabled True to produce a closed solid.
     * @param depth Positive finite total thickness in model units when enabled.
     * @return This builder.
     */
    Pipeline& SetExtrusion(bool enabled, double depth) noexcept;

    /**
     * @brief Choose a rim that follows later changes to total thickness.
     * @param mode Square, chamfered or rounded edge with a radius of one sixth of depth.
     * @return This builder.
     */
    Pipeline& SetBevel(Bevel mode) noexcept;

    /**
     * @brief Configure the front and back cap transitions.
     * @param mode Square edge, straight chamfer or rounded rim.
     * @param radius Requested inset in model units, ignored for NONE.
     * @param segments Chords per quarter circle, zero for automatic or 1 to 256.
     * @return This builder.
     */
    Pipeline& SetBevel(Bevel mode, double radius, unsigned segments = 0) noexcept;

    /**
     * @brief Obtain the original curves before any sampling or offset.
     * @return Immutable path shared across mesh edits, or nullptr on text or face failure.
     * @throws std::bad_alloc If path allocation fails.
     * @throws std::length_error If the outline exceeds container capacity.
     */
    [[nodiscard]] std::shared_ptr<const Outline> GetOutline();

    /**
     * @brief Evaluate only stages invalidated since the previous request.
     * @return Shared immutable surface, or nullptr for missing, invalid or unresolved geometry.
     * @throws std::bad_alloc If a stage cannot allocate its buffers.
     * @throws std::length_error If the run or geometry exceeds container capacity.
     */
    [[nodiscard]] std::shared_ptr<const Mesh> GetMesh();

private:

    /**
     * @brief Invalidate the planar fill and any surface built from it.
     */
    void ResetProfile() noexcept;

    /**
     * @brief Selected face, owned input string and scale in model units per em.
     */
    FontHandle  font_;
    std::string text_;
    double      size_ = kDefaultSize;

    /**
     * @brief Effective planar and solid settings, validated at evaluation time.
     */
    Extrusion options_;

    /**
     * @brief Derive the rim width from thickness until an explicit width is set.
     */
    bool automatic_radius_ = false;

    /**
     * @brief Immutable results in dependency order, null until first successful use.
     */
    std::shared_ptr<const Outline>         outline_;
    std::shared_ptr<const Detail::Profile> profile_;
    std::shared_ptr<const Mesh>            mesh_;
};

}

#endif

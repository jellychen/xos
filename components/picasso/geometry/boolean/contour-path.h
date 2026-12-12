/**
 * @file contour-path.h
 * @brief Single-precision commands retained during contour assembly.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CONTOUR_PATH_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CONTOUR_PATH_H

#include "float-rect.h"

#include <vector>

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Controls the interpretation of signed crossing counts.
 */
enum class ContourPathFillType {
    /**
     * @brief Select nonzero signed crossing counts.
     */
    WINDING,

    /**
     * @brief Select odd crossing counts.
     */
    EVEN_ODD,

    /**
     * @brief Select zero winding counts.
     */
    INVERSE_WINDING,

    /**
     * @brief Select even crossing counts.
     */
    INVERSE_EVEN_ODD,

    /**
     * @brief Use the nonzero winding convention.
     */
    DEFAULT = WINDING
};

/**
 * @brief Identify fill conventions that include the exterior.
 * @param type Interior convention or curve classification.
 * @return True when the exterior is selected.
 */
inline bool ContourPathFillTypeIsInverse(ContourPathFillType type) {
    return int(type) >= 2;
}

/**
 * @brief Selects which of the four interior classifications survive.
 */
enum ContourPathOp {
    /**
     * @brief Subtract the right operand from the left.
     */
    DIFFERENCE_OP,

    /**
     * @brief Keep the area common to both operands.
     */
    INTERSECT_OP,

    /**
     * @brief Keep the area in either operand.
     */
    UNION_OP,

    /**
     * @brief Keep the area in exactly one operand.
     */
    XOR_OP,

    /**
     * @brief Subtract the left operand from the right.
     */
    REVERSE_DIFFERENCE_OP
};

/**
 * @brief Encodes one instruction in the compact control stream.
 */
enum class ContourPathVerb {
    /**
     * @brief Start a new contour.
     */
    MOVE,

    /**
     * @brief Append a straight edge.
     */
    LINE,

    /**
     * @brief Append a polynomial quadratic.
     */
    QUAD,

    /**
     * @brief Append a rational quadratic.
     */
    CONIC,

    /**
     * @brief Append a polynomial cubic.
     */
    CUBIC,

    /**
     * @brief Return to the current contour origin.
     */
    CLOSE
};

/**
 * @brief Owns a normalized command stream with separate controls and fill convention.
 */
class ContourPath {
public:

    /**
     * @brief Selects the curve evaluator and the number of controls following the start
     *     point.
     */
    enum Verb {
        /**
         * @brief Start a new contour.
         */
        MOVE_VERB,

        /**
         * @brief Append a straight edge.
         */
        LINE_VERB,

        /**
         * @brief Append a polynomial quadratic.
         */
        QUAD_VERB,

        /**
         * @brief Append a rational quadratic.
         */
        CONIC_VERB,

        /**
         * @brief Append a polynomial cubic.
         */
        CUBIC_VERB,

        /**
         * @brief Return to the current contour origin.
         */
        CLOSE_VERB,

        /**
         * @brief End of the command stream.
         */
        DONE_VERB
    };

    /**
     * @brief Determines whether a new contour continues the current pen position.
     */
    enum AddPathMode {
        /**
         * @brief Append add path mode for add path mode.
         */
        APPEND_ADD_PATH_MODE,

        /**
         * @brief Extend add path mode for add path mode.
         */
        EXTEND_ADD_PATH_MODE
    };

    /**
     * @brief Interior convention for the normalized contour stream.
     */
    ContourPathFillType fill_ = ContourPathFillType::WINDING;

    /**
     * @brief Command sequence indexing the packed controls.
     */
    std::vector<ContourPathVerb> verbs_;

    /**
     * @brief Controls in increasing parameter order.
     */
    std::vector<FloatPoint> pts_;

    /**
     * @brief Test whether the geometry is empty.
     * @return True when the geometry is empty.
     */
    bool IsEmpty() const {
        return verbs_.empty();
    }

    /**
     * @brief Reject infinite coordinates and unordered floating-point values.
     * @return True when all tested values are finite.
     */
    bool IsFinite() const {
        return std::all_of(pts_.begin(), pts_.end(), [](auto p) { return p.IsFinite(); });
    }

    /**
     * @brief Read the fill type.
     * @return Winding convention retained with the command stream.
     */
    ContourPathFillType GetFillType() const {
        return fill_;
    }

    /**
     * @brief Check whether the unbounded exterior belongs to the fill.
     * @return True when the exterior is selected.
     */
    bool IsInverseFillType() const {
        return ContourPathFillTypeIsInverse(fill_);
    }

    /**
     * @brief Complement the interior while retaining the winding convention.
     */
    void ToggleInverseFillType() {
        fill_ = ContourPathFillType(int(fill_) ^ 2);
    }

    /**
     * @brief Transfer the path with a replacement fill convention.
     * @param f Interior convention of the output.
     * @return Owned path with the requested fill rule.
     */
    ContourPath MakeFillType(ContourPathFillType f) {
        fill_ = f;
        return std::move(*this);
    }

    /**
     * @brief Read the control sequence in drawing order.
     * @return Control sequence in drawing order.
     */
    std::span<const FloatPoint> Points() const {
        return pts_;
    }

    /**
     * @brief Read the axis-aligned enclosure in path units.
     * @return Axis-aligned enclosure of the controls.
     */
    FloatRect GetBounds() const {
        return FloatRect::Bounds(pts_);
    }

    /**
     * @brief Recognize a closed axis-aligned rectangle allowing redundant collinear edges.
     * @param bounds Axis-aligned limits in path coordinates.
     * @return True when the input represents a rectangle.
     */
    bool IsRect(FloatRect* bounds) const;

    /**
     * @brief Check whether the contour has a consistent turn direction.
     * @return True when the contour has a consistent turn direction.
     */
    bool IsConvex() const;

    /**
     * @brief Construct a clockwise rectangle from normalized bounds.
     * @param bounds Axis-aligned limits in path coordinates.
     * @return Owned clockwise rectangle contour.
     */
    static ContourPath Rect(FloatRect bounds);
};

}

#endif

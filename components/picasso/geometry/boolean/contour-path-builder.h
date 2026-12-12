/**
 * @file contour-path-builder.h
 * @brief Append and join directed curve fragments.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CONTOUR_PATH_BUILDER_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CONTOUR_PATH_BUILDER_H

#include "contour-path.h"

#include <optional>

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Append controls in path order and coalesce consecutive moves.
 */
class ContourPathBuilder : public ContourPath {
public:

    /**
     * @brief Start an empty command stream with the specified interior rule.
     * @param f Interior convention of the output.
     */
    explicit ContourPathBuilder(ContourPathFillType f = ContourPathFillType::WINDING) {
        fill_ = f;
    }

    /**
     * @brief Restore the initial state for another input.
     */
    void Reset() {
        verbs_.clear();
        pts_.clear();
    }

    /**
     * @brief Establish the starting point of the next contour.
     * @param p Position in path coordinates.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    void MoveTo(FloatPoint p) {
        if (!verbs_.empty() && verbs_.back() == ContourPathVerb::MOVE) {
            pts_.back() = p;
            return;
        }
        /*
         * Short loops typically need a move, a few edges and a close. Seed
         * both arrays once, only for builders that actually emit geometry.
         */
        if (verbs_.empty() && !verbs_.capacity()) {
            verbs_.reserve(8);
            pts_.reserve(12);
        }
        verbs_.push_back(ContourPathVerb::MOVE);
        pts_.push_back(p);
    }

    /**
     * @brief Extend the current contour with a straight edge.
     * @param p Position in path coordinates.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    void LineTo(FloatPoint p) {
        verbs_.push_back(ContourPathVerb::LINE);
        pts_.push_back(p);
    }

    /**
     * @brief Append a quadratic retaining its interior control.
     * @param a First interior control.
     * @param b Final endpoint.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    void QuadTo(FloatPoint a, FloatPoint b) {
        verbs_.push_back(ContourPathVerb::QUAD);
        pts_.push_back(a);
        pts_.push_back(b);
    }

    /**
     * @brief Append a cubic retaining both interior controls.
     * @param a First interior control.
     * @param b Second interior control.
     * @param c Final endpoint.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    void CubicTo(FloatPoint a, FloatPoint b, FloatPoint c) {
        verbs_.push_back(ContourPathVerb::CUBIC);
        pts_.push_back(a);
        pts_.push_back(b);
        pts_.push_back(c);
    }

    /**
     * @brief Close the current contour at its starting point.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    void Close() {
        if (!verbs_.empty() && verbs_.back() != ContourPathVerb::CLOSE) {
            verbs_.push_back(ContourPathVerb::CLOSE);
        }
    }

    /**
     * @brief Transfer ownership of completed contours to the caller.
     * @return Owned contours removed from the builder.
     */
    ContourPath Detach() {
        ContourPath p = std::move(*this);
        Reset();
        return p;
    }

    /**
     * @brief Append the original contour controls without degree reduction.
     * @param p Borrowed contour stream.
     */
    void AddRaw(const ContourPath& p) {
        verbs_.insert(verbs_.end(), p.verbs_.begin(), p.verbs_.end());
        pts_.insert(pts_.end(), p.pts_.begin(), p.pts_.end());
    }

    /**
     * @brief Register the path.
     * @param other Other geometry participating in the comparison.
     * @param mode Policy for joining the incoming contour.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    void AddPath(const ContourPath& other, AddPathMode mode);
};

namespace ContourPathPriv {

/**
 * @brief Reverse a contour while continuing from the current endpoint.
 * @param out Destination for the accepted candidate.
 * @param path Source contour stream.
 */
void ReversePathTo(ContourPathBuilder* out, const ContourPath& path);

/**
 * @brief Append contours with their control order reversed.
 * @param out Destination for the accepted candidate.
 * @param path Source contour stream.
 */
void ReverseAddPath(ContourPathBuilder* out, const ContourPath& path);
}

}

#endif

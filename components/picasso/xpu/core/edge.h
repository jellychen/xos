/**
 * @file edge.h
 * @brief Sweep geometry for edge.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_EDGE_H
#define XOS_PICASSO_XPU_CORE_EDGE_H

#include "chain-edge.h"
#include "line.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Directed segment with independent links for both incident faces.
 * @details Keep endpoints, line coefficients and active neighbors together for intersection
 * tests. Polygon emission only traverses forward, so each face needs a single chain link.
 */
struct Triangulator::Edge : ChainEdge {
    /**
     * @brief Initialize directed segment with independent links for both incident faces.
     * @param top Earlier endpoint.
     * @param bottom Later endpoint.
     * @param winding Signed crossing count.
     * @param type Role of the segment in the mesh.
     */
    Edge(Vertex* top, Vertex* bottom, int winding, EdgeType type)
        : ChainEdge(top, bottom, winding, type),
          line_(top, bottom),
          left_(nullptr),
          right_(nullptr),
          prev_edge_above_(nullptr),
          next_edge_above_(nullptr),
          prev_edge_below_(nullptr),
          next_edge_below_(nullptr),
          left_poly_(nullptr),
          right_poly_(nullptr) {
    }

    /**
     * @brief Supporting line recomputed whenever an endpoint changes.
     */
    Line line_;

    /**
     * @brief Previous active edge across the sweep.
     */
    Edge* left_;

    /**
     * @brief Next active edge across the sweep.
     */
    Edge* right_;

    /**
     * @brief Preceding segment in the fan above the vertex.
     */
    Edge* prev_edge_above_;

    /**
     * @brief Following segment in the fan above the vertex.
     */
    Edge* next_edge_above_;

    /**
     * @brief Preceding segment in the fan below the vertex.
     */
    Edge* prev_edge_below_;

    /**
     * @brief Following segment in the fan below the vertex.
     */
    Edge* next_edge_below_;

    /**
     * @brief Region bordering the left side.
     */
    Poly* left_poly_;

    /**
     * @brief Region bordering the right side.
     */
    Poly* right_poly_;

    /**
     * @brief Evaluate the signed implicit line equation at a device point.
     * @param p Device position in pixels.
     * @return Signed line value, zero on the supporting line.
     */
    double Dist(const FloatPoint& p) const {
        /*
         * Coerce points coincident with the vertices to have dist = 0, since converting from
         * a double intersection point back to float storage might construct a point that's no
         * longer on the ideal line.
         */
        return (p == top_->point_ || p == bottom_->point_) ? 0.0 : line_.Dist(p);
    }

    /**
     * @brief Test whether the oriented segment lies right of the sample.
     * @param v Vertex at the current sweep position.
     * @return True when the oriented segment lies right of the sample.
     */
    bool IsRightOf(const Vertex& v) const {
        return this->Dist(v.point_) < 0.0;
    }

    /**
     * @brief Test whether the oriented segment lies left of the sample.
     * @param v Vertex at the current sweep position.
     * @return True when the oriented segment lies left of the sample.
     */
    bool IsLeftOf(const Vertex& v) const {
        return this->Dist(v.point_) > 0.0;
    }

    /**
     * @brief Refresh the supporting line after moving an endpoint.
     */
    void Recompute() {
        line_ = Line(top_, bottom_);
    }

    /**
     * @brief Insert a segment into the incoming fan in angular order.
     * @param v Vertex at the current sweep position.
     * @param c Lexicographic sweep order.
     */
    void InsertAbove(Vertex* v, const Comparator& c);

    /**
     * @brief Link a strictly ordered edge into the incoming fan.
     * @param v Vertex owning the incoming fan.
     * @pre The endpoints are distinct and sorted in sweep order.
     */
    void LinkAbove(Vertex* v);

    /**
     * @brief Insert a segment into the outgoing fan in angular order.
     * @param v Vertex at the current sweep position.
     * @param c Lexicographic sweep order.
     */
    void InsertBelow(Vertex* v, const Comparator& c);

    /**
     * @brief Link a strictly ordered edge into the outgoing fan.
     * @param v Vertex owning the outgoing fan.
     * @pre The endpoints are distinct and sorted in sweep order.
     */
    void LinkBelow(Vertex* v);

    /**
     * @brief Unlink the segment from both endpoint adjacency lists.
     */
    void Disconnect();

    /**
     * @brief Intersect adjacent edges after the sweep has rejected shared starts and ends.
     * @pre Both edges have live endpoints, distinct starts and distinct ends.
     * @param other Second primitive in the comparison.
     * @param p Output intersection in device pixels.
     * @param alpha Coverage in the range zero to 255.
     * @return True for a finite intersection.
     */
    bool IntersectAdjacent(const Edge& other, FloatPoint& p, std::uint8_t& alpha) const;

    /**
     * @brief Intersect two offset connectors without building sweep adjacency.
     * @param first First endpoint with a live offset partner.
     * @param second Second endpoint with a live offset partner.
     * @param point Intersection in device pixels on success.
     * @param alpha Interpolated coverage on success.
     * @return True when two distinct connectors intersect within both segments.
     */
    static bool
    IntersectConnectors(Vertex* first, Vertex* second, FloatPoint& point, std::uint8_t& alpha);

    /**
     * @brief Check that both endpoint links are present.
     * @return True when both endpoint links are present.
     */
    bool HasTopAndBottom() const {
        return top_ != nullptr && bottom_ != nullptr;
    }
};

}

#endif

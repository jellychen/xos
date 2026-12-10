/**
 * @file
 * @brief Tests support envelopes against model sections and previously selected structures.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_FOOTPRINT_H
#define PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_FOOTPRINT_H

#include "../../geometry/edge-index.h"

#include <map>
#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief A closed capsule enclosing all beads of one support section in local coordinates.
 */
struct SupportFootprint {
    /**
     * @brief Endpoints of the core segment in millimeters.
     */
    glm::dvec2 a_, b_;
    /**
     * @brief Outer envelope radius in millimeters.
     */
    double radius_;
};

/**
 * @brief Tests containment or clearance of the entire capsule, including holes.
 * @param model Indexed model on the tested layer.
 * @param footprint Local support envelope.
 * @param gap Additional boundary clearance in millimeters.
 * @param inside Whether this is a model footing rather than a route in air.
 * @return True if the entire envelope is on the required side of every boundary.
 */
[[nodiscard]] bool FitsSupportSection(
    const EdgeIndex&        model,
    const SupportFootprint& footprint,
    double                  gap,
    bool                    inside);

/**
 * @brief Verifies continuous model extrusion under one base stroke of an elevated support.
 * @param layer Already planned model layer under the footing.
 * @param a Base stroke start in input XY.
 * @param b Base stroke end in input XY.
 * @return True when model beads cover the entire center stroke.
 */
[[nodiscard]] bool HasDepositedFooting(const Layer& layer, glm::dvec2 a, glm::dvec2 b);

/**
 * @brief Reserves complete sections of accepted routes and queries nearby envelopes by Y.
 */
class SupportOccupancy {
public:

    /**
     * @brief Allocates empty row indices for one job.
     * @param layers Number of deposition layers.
     */
    explicit SupportOccupancy(std::size_t layers);

    /**
     * @brief Reservation handles belong to the original interval index.
     */
    SupportOccupancy(const SupportOccupancy&)            = delete;
    SupportOccupancy& operator=(const SupportOccupancy&) = delete;

    /**
     * @brief Tests whether another structure would occupy the same space.
     * @param layer Zero-based deposition layer.
     * @param footprint Envelope being considered.
     * @return True when two support envelopes overlap.
     */
    [[nodiscard]] bool Overlaps(std::size_t layer, const SupportFootprint& footprint) const;

    /**
     * @brief Records an accepted support envelope for later region decisions.
     * @param layer Zero-based deposition layer.
     * @param footprint Occupied envelope in local XY.
     */
    void Add(std::size_t layer, const SupportFootprint& footprint);

    /**
     * @brief Keeps all issued paths and releases their rollback handles.
     */
    void Commit() noexcept;

    /**
     * @brief Discards trial reservations and their matching appended layer paths.
     * @param layers Destination used when emitting the current group.
     */
    void Rollback(std::span<Layer> layers);

private:

    /**
     * @brief Per-layer envelopes ordered by their lowest Y coordinate.
     */
    std::vector<std::multimap<double, SupportFootprint>> rows_;
    /**
     * @brief Largest interval extent per layer for the bounded overlap lookup.
     */
    std::vector<double> heights_;
    /**
     * @brief Stable reservation handles since the last committed region.
     */
    std::vector<std::pair<std::size_t, std::multimap<double, SupportFootprint>::iterator>> pending_;
};

}

#endif

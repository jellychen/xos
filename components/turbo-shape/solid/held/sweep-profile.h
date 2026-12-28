/**
 * @file sweep-profile.h
 * @brief Shares sketch placement, join and separation checks between sheet sweeps.
 */

#ifndef TS_SOLID_HELD_SWEEP_PROFILE_H
#define TS_SOLID_HELD_SWEEP_PROFILE_H

#include "swept-sheet.h"
#include "solid/construct/plane-loops.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Keeps sketch and rail validation separate from the construction of topology.
 */
struct SweepProfile {
    using Cycle = PlaneLoops::Cycle;
    using Paths = std::vector<std::vector<glm::dvec2>>;

    /**
     * @brief Spatial curves indexed in sketch order, grouped into closed and open chains.
     */
    PlanarChart                chart_;
    std::vector<Curve>         curves_;
    std::vector<Cycle>         chains_;
    std::vector<unsigned char> open_;
    /**
     * @brief Maximum joining gap, usable chord bound and uncertainty of the accepted paths.
     */
    double residual_ = 0., limit_ = 0., uncertainty_ = 0.;

    /**
     * @brief Lifts all chains and splits a closed single generator into two real edges.
     * @param plane Sketch placement.
     * @param chains Continuous sketch chains in input order.
     * @return True for valid curves within the chain and control budgets.
     */
    [[nodiscard]] bool Read(const PlaneForm& plane, std::span<const SketchChain> chains);

    /**
     * @brief Verifies each chain and the clearance between different chains.
     * @param limit Chord error budget.
     * @param resolution Model rounding and join tolerance.
     * @param paths Optional projected paths for later axis classification.
     * @return True for disjoint, regular open paths and simple loops.
     */
    [[nodiscard]] bool Check(double limit, double resolution, Paths* paths = nullptr);

    /**
     * @brief Checks a planar arrangement using the open flags of the source chains.
     * @param paths One ordered path per chain.
     * @param epsilon Maximum separation uncertainty.
     * @return True when every nonadjacent edge has certified clearance.
     */
    [[nodiscard]] bool Separate(const Paths& paths, double epsilon);

private:

    /**
     * @brief Lifts and joins one chain.
     * @param chain Input segments.
     * @return True if its endpoints match and all weights are positive.
     */
    [[nodiscard]] bool Add(const SketchChain& chain);
};

}

#endif

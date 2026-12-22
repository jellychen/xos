/**
 * @file junctions.h
 * @brief Matches a long exposed edge to its opposing chain without adding a zero-area cap.
 */

#ifndef TS_SOUP_DOCTOR_JUNCTIONS_H
#define TS_SOUP_DOCTOR_JUNCTIONS_H

#include "polygon-map.h"

#include <unordered_map>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Collects monotone cracks during one boundary walk and applies them in one mesh pass.
 */
class Junctions final {
public:

    /**
     * @brief Recognizes a straight rim sampled differently on its two sides.
     * @param map Candidate containing the boundary vertices.
     * @param rim Cap traversal, consumed only when the long side has an opposing chain.
     * @return True if the rim was queued and needs no cap.
     */
    [[nodiscard]] bool Collect(const PolygonMap& map, Ring& rim);

    /**
     * @brief Inserts missing samples on matching source sides without moving any vertex.
     * @param map Unpublished candidate with the original directed sides.
     * @param firstCap Number of faces present before capping.
     * @param details Receives the number of subdivided long edges.
     * @return False if a chain is ambiguous or would change a warped owner's decomposition.
     */
    [[nodiscard]] bool Apply(PolygonMap& map, size_t firstCap, RepairDetails& details) const;

private:

    /**
     * @brief Directed long edge to complete sequence of source vertices, including endpoints.
     */
    std::unordered_map<uint64_t, Ring> chains_;
};

}

#endif

/**
 * @file uv-accurate.cc
 * @brief Transfers seam-aware corner coordinates only after the entire unwrap succeeds.
 */

#include "uv.h"

#include "soup/soup.h"
#include "soup/soup-face-iterator.h"
#include "soup/soup-stitched-edges.h"
#include "unfold/uv.h"

namespace XOS::TS {

/**
 * @brief Unwraps the soup into per-corner coordinates and commits only a complete solution.
 * @param edges Edges participating in the operation.
 * @return True if the requested operation succeeds.
 */
bool SoupUV::Accurate(const SoupStitchedEdges* edges) {
    if (!soup_ || soup_->Empty() || !soup_->Check()) {
        return false;
    }
    Span::XContainer<Span::Vec2F32> output(soup_->FacesIndices().Count());
    std::fill(output.View().begin(), output.View().end(), glm::vec2(0));
    std::vector<const float*> coordinates;
    std::vector<float*>       destinations;
    UV                        unfold;
    unfold.GeoBegin();
    SoupFaceIterator face(soup_);
    try {
        do {
            const auto  count = face.GetVerticesCount();
            const auto* ids   = face.GetVerticesIndicesBuffer();
            if (count < 3 || !ids) {
                return false;
            }
            const auto start = face.GetVerticesIndicesBufferOffset();
            coordinates.resize(count);
            destinations.resize(count);
            for (size_t i = 0; i < count; ++i) {
                coordinates[i]  = glm::value_ptr(soup_->GetPosition(ids[i]));
                destinations[i] = glm::value_ptr(output.At(start + i));
            }
            unfold.GeoAddFace(
                static_cast<UV::Key>(face.Index()),
                count,
                ids,
                coordinates.data(),
                destinations.data());
        } while (face.Next());
        if (edges) {
            for (const auto& edge : edges->Edges()) {
                UV::Key pair[] = {edge.a_, edge.b_};
                unfold.GeoSetSeam(pair);
            }
        }
        unfold.GeoEnd(true, true);
        if (!unfold.TrySolve()) {
            return false;
        }
    } catch (const std::invalid_argument&) {
        return false;
    }
    soup_->vertices_uv_.Clear();
    soup_->faces_vertices_uv_ = std::move(output);
    return true;
}
}

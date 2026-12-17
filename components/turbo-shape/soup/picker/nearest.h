/**
 * @file nearest.h
 * @brief Nearest for polygon soup.
 */

#ifndef TS_SOUP_PICKER_NEAREST_H
#define TS_SOUP_PICKER_NEAREST_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "soup/soup.h"
#include "soup/edge.h"

namespace XOS::TS {

class SoupPicker;

/**
 * @brief Soup nearest for polygon soup.
 */
class SoupNearest final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup nearest from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    SoupNearest(const Soup* soup);

    /**
     * @brief Updates the face.
     * @param face Face to process.
     * @param offset Displacement or starting offset.
     * @param count Number of entries to process.
     */
    void SetFace(int face, size_t offset, size_t count);

    /**
     * @brief Updates the point.
     * @param point Point in model coordinates.
     */
    void SetPoint(const glm::vec3& point);

    /**
     * @brief Updates the picker result.
     * @param picker Picker.
     * @return True on success, false if the input or operation is invalid.
     */
    bool SetPickerResult(const SoupPicker& picker);

    /**
     * @brief Calculates the vertex.
     * @return Vertex.
     */
    int CalcVertex() const;

    /**
     * @brief Calculates the edge.
     * @return Computed soup edge key.
     */
    SoupEdgeKey CalcEdge() const;

private:

    /**
     * @brief Polygon soup associated with the current operation.
     */
    const Soup* soup_ = nullptr;

    /**
     * @brief Point.
     */
    glm::vec3 point_ = {0, 0, 0};

    /**
     * @brief Face associated with this record.
     */
    int face_ = -1;

    /**
     * @brief Offset of the face indices.
     */
    size_t face_indices_offset_ = 0;

    /**
     * @brief Number of entries belonging to each face.
     */
    size_t face_indices_count_ = 0;
};

}

#endif

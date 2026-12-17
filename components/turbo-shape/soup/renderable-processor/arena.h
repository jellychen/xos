/**
 * @file arena.h
 * @brief Arena for polygon soup.
 */

#ifndef TS_SOUP_RENDERABLE_PROCESSOR_ARENA_H
#define TS_SOUP_RENDERABLE_PROCESSOR_ARENA_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "soup/soup.h"
#include "soup/soup-unfold.h"
#include "soup/tess/indices.h"
#include "soup/tess/triangulator.h"

namespace XOS::TS {

/**
 * @brief Soup renderable processor arena for polygon soup.
 */
class SoupRenderableProcessorArena final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup renderable processor arena with its default state.
     */
    SoupRenderableProcessorArena() = default;

    /**
     * @brief Selects the polygon soup used by subsequent operations.
     * @param soup Shared soup handle.
     */
    void SetSoup(std::shared_ptr<Soup> soup);

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Calculates the vertices normal.
     * @return True if the requested operation succeeds.
     */
    bool CalcVerticesNormal();

    /**
     * @brief Retrieves the unfold UV of the soup renderable processor arena.
     * @return True if the requested operation succeeds.
     */
    bool UnfoldUV();

    /**
     * @brief Retrieves the tess of the soup renderable processor arena.
     * @return True if the requested operation succeeds.
     */
    bool Tess();

    /**
     * @brief Checks for content.
     * @return True if geometry is available.
     */
    bool HasContent() const;

    /**
     * @brief Checks for vertices normal.
     * @return True if vertices normal is available.
     */
    bool HasVerticesNormal() const;

private:

    /**
     * @brief Shared ownership of the input soup.
     */
    std::shared_ptr<Soup> input_soup_;

    /**
     * @brief Unfolded.
     */
    Soup unfolded_;

    /**
     * @brief Indices container.
     */
    SoupTrianglesIndicesContainer indices_container_;
};

}

#endif

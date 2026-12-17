/**
 * @file merger.h
 * @brief Merger for polygon soup.
 */

#ifndef TS_SOUP_MISC_MERGER_H
#define TS_SOUP_MISC_MERGER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"

namespace XOS::TS {

/**
 * @brief Soup merger for polygon soup.
 */
class SoupMerger final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup merger with its default state.
     */
    SoupMerger() = default;

    /**
     * @brief Transfers the soup merger state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupMerger(SoupMerger&& other) = delete;

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupMerger& operator=(SoupMerger&& other) = delete;

    /**
     * @brief Builds the soup merger from the current inputs.
     * @return Shared result, or null when the input cannot be converted.
     */
    std::shared_ptr<Soup> Build();

    /**
     * @brief Inserts the supplied entry into the current collection.
     * @param soup Polygon soup borrowed for the operation.
     * @param matrix Transformation matrix.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Add(Soup* soup, const glm::mat4& matrix);

    /**
     * @brief Adds the with parameters.
     * @param soup Polygon soup borrowed for the operation.
     * @return True on success, false if the input or operation is invalid.
     */
    bool AddWithParameters(Soup* soup);

private:

    /**
     * @brief Number of vertices entries.
     */
    size_t vertices_count_ = 0;

    /**
     * @brief Creator.
     */
    SoupCreator creator_;
};

}

#endif

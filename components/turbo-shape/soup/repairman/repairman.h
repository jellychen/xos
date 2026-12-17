/**
 * @file repairman.h
 * @brief Repairman for polygon soup.
 */

#ifndef TS_SOUP_REPAIRMAN_REPAIRMAN_H
#define TS_SOUP_REPAIRMAN_REPAIRMAN_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Soup repairman for polygon soup.
 */
class SoupRepairman final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Retains shared ownership of the soup for the lifetime of this soup repairman.
     * @param soup Shared soup handle.
     */
    SoupRepairman(std::shared_ptr<Soup> soup);

    /**
     * @brief Reconstructs triangle connectivity through the manifold builder.
     * @return Repaired triangle soup, or null for empty input or a failed reconstruction.
     * @throws std::runtime_error If a face is not triangular.
     */
    std::shared_ptr<Soup> Remesh0();

    /**
     * @brief Extracts the exterior shell and projects it onto the input triangles.
     * @return Repaired triangle soup, or null for empty input or a failed reconstruction.
     * @throws std::runtime_error If a face is not triangular.
     */
    std::shared_ptr<Soup> Remesh1();

    /**
     * @brief Rebuilds an indexed triangle soup using the manifold builder.
     * @param soup Shared soup handle.
     * @return Repaired triangle soup, or null for empty input or a failed reconstruction.
     * @throws std::runtime_error If a face is not triangular.
     */
    static std::shared_ptr<Soup> TryRemesh0(std::shared_ptr<Soup> soup);

    /**
     * @brief Reconstructs an exterior shell around the input triangles.
     * @param soup Shared soup handle.
     * @return Repaired triangle soup, or null for empty input or a failed reconstruction.
     * @throws std::runtime_error If a face is not triangular.
     */
    static std::shared_ptr<Soup> TryRemesh1(std::shared_ptr<Soup> soup);

private:

    /**
     * @brief Polygon soup associated with the current operation.
     */
    std::shared_ptr<Soup> soup_;
};

}

#endif

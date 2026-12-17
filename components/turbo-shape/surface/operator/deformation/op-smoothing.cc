/**
 * @file op-smoothing.cc
 * @brief Op smoothing for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/smoothing.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Applies a checked explicit smoothing edit.
 * @param iters Number of half-steps.
 * @param useUniformLaplace Whether to use uniform Laplacian weights.
 * @return True if the requested operation succeeds.
 */
bool OP::Smoothing(unsigned int iters, bool useUniformLaplace) {
    return mesh_ && TryExplicitSmoothing(*mesh_, iters, useUniformLaplace);
}

}

/**
 * @file publication-witness.h
 * @brief Confirmed reference ids for the private publication fault fixture.
 */

#ifndef STRATA_BENCHMARK_PUBLICATION_WITNESS_H
#define STRATA_BENCHMARK_PUBLICATION_WITNESS_H

#include <cstdint>

namespace XOS::Strata::Detail {

/**
 * @brief The test controller keeps this immutable witness outside the disposable volume.
 */
struct PublicationWitness {
    /**
     * @brief Retained file versions of root, A, B and B's child C.
     */
    std::int64_t root_ = 0, a_ = 0, b_ = 0, c_ = 0;

    /**
     * @brief Fully synced main identities before the interrupted operation.
     */
    std::int64_t first_ = 0, second_ = 0, third_ = 0, fourth_ = 0;
};

}

#endif

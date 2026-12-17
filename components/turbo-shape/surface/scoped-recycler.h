/**
 * @file scoped-recycler.h
 * @brief Isolates reusable slots while working on a private surface version.
 */

#ifndef TS_SURFACE_SCOPED_RECYCLER_H
#define TS_SURFACE_SCOPED_RECYCLER_H

#include "recycler-local-arena.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Binds an empty thread-local recycler until its owning transaction leaves scope.
 */
class ScopedRecycler final {
public:

    /**
     * @brief Saves any enclosing recycler without consuming its slots.
     */
    ScopedRecycler() : arena_(RecyclerLocalArena::GetInstance()), previous_(arena_.GetRecycler()) {
        arena_.SetRecycler(&local_);
    }

    /**
     * @brief Restores the enclosing transaction on successful publication or early exit.
     */
    ~ScopedRecycler() {
        arena_.SetRecycler(previous_);
    }

private:

    /**
     * @brief Thread-local binding and its previous non-owning value.
     */
    RecyclerLocalArena& arena_;
    Recycler*           previous_;

    /**
     * @brief Slots belonging exclusively to the current candidate.
     */
    Recycler local_;
};

}

#endif

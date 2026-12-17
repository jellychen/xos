/**
 * @file arena.cc
 * @brief Arena for polygon soup.
 */

#include "arena.h"

namespace XOS::TS {

/**
 * @brief Selects the polygon soup used by subsequent operations.
 * @param soup Shared soup handle.
 */
void SoupRenderableProcessorArena::SetSoup(std::shared_ptr<Soup> soup) {
    input_soup_ = std::move(soup);
    unfolded_.Clear();
    indices_container_.Clear();
}

/**
 * @brief Restores the initial state.
 */
void SoupRenderableProcessorArena::Reset() {
    input_soup_ = nullptr;
    unfolded_.Clear();
    indices_container_.Clear();
}

/**
 * @brief Calculates the vertices normal.
 * @return True if the requested operation succeeds.
 */
bool SoupRenderableProcessorArena::CalcVerticesNormal() {
    if (!input_soup_ || input_soup_->Empty()) {
        return false;
    }
    input_soup_->CalcVerticesNormalIfNeed();
    return true;
}

/**
 * @brief Retrieves the unfold UV of the soup renderable processor arena.
 * @return True if the requested operation succeeds.
 */
bool SoupRenderableProcessorArena::UnfoldUV() {
    if (!input_soup_ || input_soup_->Empty()) {
        return false;
    }

    return SoupUnfold::TryUnfold(input_soup_.get(), &unfolded_);
}

/**
 * @brief Retrieves the tess of the soup renderable processor arena.
 * @return True if the requested operation succeeds.
 */
bool SoupRenderableProcessorArena::Tess() {
    if (!input_soup_ || input_soup_->Empty()) {
        return false;
    }

    Soup* soup = input_soup_.get();
    if (!unfolded_.Empty()) {
        soup = &unfolded_;
    }

    indices_container_.Clear();
    return SoupTriangulator::Perform(soup, &indices_container_, true);
}

/**
 * @brief Checks for content.
 * @return True if geometry is available.
 */
bool SoupRenderableProcessorArena::HasContent() const {
    if (!unfolded_.Empty()) {
        return true;
    }

    if (input_soup_ && !input_soup_->Empty()) {
        return true;
    }

    return false;
}

/**
 * @brief Checks for vertices normal.
 * @return True if vertices normal is available.
 */
bool SoupRenderableProcessorArena::HasVerticesNormal() const {
    if (!unfolded_.Empty()) {
        return unfolded_.HasVerticesNormal();
    }

    if (input_soup_ && !input_soup_->Empty()) {
        return input_soup_->HasVerticesNormal();
    }

    return false;
}

}

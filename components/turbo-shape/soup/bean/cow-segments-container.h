/**
 * @file cow-segments-container.h
 * @brief Polygon soup access to the shared copy-on-write implementation.
 */

#ifndef TS_SOUP_BEAN_COW_SEGMENTS_CONTAINER_H
#define TS_SOUP_BEAN_COW_SEGMENTS_CONTAINER_H

#include "base/mem/cow-segments-container.h"
#include "cow-shared-ptr.h"

namespace XOS::TS {
template <class T, size_t CellSize = 64>
using CowSegmentsContainer = Base::Storage::CowSegmentsContainer<T, CellSize>;
}

#endif

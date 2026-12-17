/**
 * @file heap.h
 * @brief Heap used by decimation.
 */

#ifndef TS_SURFACE_ALGORITHMS_HEAP_H
#define TS_SURFACE_ALGORITHMS_HEAP_H

#include "decimation.h"
#include "misc.h"
#include "normals.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Heap for halfedge connectivity.
 */
template <class HeapEntry, class HeapInterface>
class Heap : private std::vector<HeapEntry> {
public:

    using This = Heap<HeapEntry, HeapInterface>;

    /**
     * @brief Constructor.
     */
    Heap() : HeapVector() {
    }

    /**
     * @brief Construct with a given HeapInterface.
     * @param i Element index.
     */
    Heap(const HeapInterface& i) : HeapVector(), interface_(i) {
    }

    /**
     * @brief Destructor.
     */
    ~Heap() = default;

    /**
     * @brief Clear the heap.
     */
    void clear() {
        HeapVector::clear();
    }

    /**
     * @brief Is heap empty?
     * @return True when the active range is empty.
     */
    bool empty() {
        return HeapVector::empty();
    }

    /**
     * @brief Returns the size of heap.
     * @return Current number of elements.
     */
    unsigned int size() {
        return (unsigned int)HeapVector::size();
    }

    /**
     * @brief Reserve space for N entries.
     * @param n Element count.
     */
    void reserve(unsigned int n) {
        HeapVector::reserve(n);
    }

    /**
     * @brief Reset heap position to -1 (not in heap).
     * @param h Heap entry used for this operation.
     */
    void ResetHeapPosition(HeapEntry h) {
        interface_.SetHeapPosition(h, -1);
    }

    /**
     * @brief Is an entry in the heap?
     * @param h Heap entry used for this operation.
     * @return True when the heap is stored.
     */
    bool IsStored(HeapEntry h) {
        return interface_.GetHeapPosition(h) != -1;
    }

    /**
     * @brief Insert the entry h.
     * @param h Heap entry used for this operation.
     */
    void insert(HeapEntry h) {
        This::push_back(h);
        Upheap(size() - 1);
    }

    /**
     * @brief Get the first entry.
     * @return Front.
     */
    HeapEntry front() {
        assert(!empty());
        return Entry(0);
    }

    /**
     * @brief Delete the first entry.
     */
    void pop_front() {
        assert(!empty());
        interface_.SetHeapPosition(Entry(0), -1);
        if (size() > 1) {
            Entry(0, Entry(size() - 1));
            HeapVector::resize(size() - 1);
            Downheap(0);
        } else {
            HeapVector::resize(size() - 1);
        }
    }

    /**
     * @brief Remove an entry.
     * @param h Heap entry used for this operation.
     */
    void Remove(HeapEntry h) {
        int pos = interface_.GetHeapPosition(h);
        interface_.SetHeapPosition(h, -1);

        assert(pos != -1);
        assert((unsigned int)pos < size());

        /*
         * Last item ?
         */
        if ((unsigned int)pos == size() - 1) {
            HeapVector::resize(size() - 1);
        } else {
            /*
             * Move last elem to pos.
             */
            Entry(pos, Entry(size() - 1));
            HeapVector::resize(size() - 1);
            Downheap(pos);
            Upheap(pos);
        }
    }

    /**
     * @brief Update an entry: change the key and update the position to reestablish the heap
     * property.
     * @param h Heap entry used for this operation.
     */
    void Update(HeapEntry h) {
        int pos = interface_.GetHeapPosition(h);
        assert(pos != -1);
        assert((unsigned int)pos < size());
        Downheap(pos);
        Upheap(pos);
    }

    /**
     * @brief Check heap condition. true if heap condition is satisfied, false if not.
     * @return True if the requested invariants hold.
     */
    bool Check() {
        bool         ok(true);
        unsigned int i, j;
        for (i = 0; i < size(); ++i) {
            if (((j = Left(i)) < size()) && interface_.Greater(Entry(i), Entry(j))) {
                ok = false;
            }
            if (((j = Right(i)) < size()) && interface_.Greater(Entry(i), Entry(j))) {
                ok = false;
            }
        }

        return ok;
    }

private:

    using HeapVector = std::vector<HeapEntry>;

    /**
     * @brief Upheap. Establish heap property.
     * @param idx Zero-based index.
     */
    void Upheap(unsigned int idx) {
        HeapEntry    h = Entry(idx);
        unsigned int parentIdx;

        while ((idx > 0) && interface_.Less(h, Entry(parentIdx = Parent(idx)))) {
            Entry(idx, Entry(parentIdx));
            idx = parentIdx;
        }

        Entry(idx, h);
    }

    /**
     * @brief Downheap. Establish heap property.
     * @param idx Zero-based index.
     */
    void Downheap(unsigned int idx) {
        HeapEntry    h = Entry(idx);
        unsigned int childIdx;
        unsigned int s = size();

        while (idx < s) {
            childIdx = Left(idx);
            if (childIdx >= s) {
                break;
            }

            if ((childIdx + 1 < s) && (interface_.Less(Entry(childIdx + 1), Entry(childIdx)))) {
                ++childIdx;
            }

            if (interface_.Less(h, Entry(childIdx))) {
                break;
            }

            Entry(idx, Entry(childIdx));
            idx = childIdx;
        }

        Entry(idx, h);
    }

    /**
     * @brief Accesses a heap element by its current position.
     * @param idx Zero-based index.
     * @return Entry.
     */
    HeapEntry Entry(unsigned int idx) {
        assert(idx < size());
        return (This::operator[](idx));
    }

    /**
     * @brief Accesses a heap element by its current position.
     * @param idx Zero-based index.
     * @param h Heap entry used for this operation.
     */
    void Entry(unsigned int idx, HeapEntry h) {
        assert(idx < size());
        This::operator[](idx) = h;
        interface_.SetHeapPosition(h, idx);
    }

    /**
     * @brief Computes the parent position in the heap.
     * @param i Element index.
     * @return Parent.
     */
    unsigned int Parent(unsigned int i) {
        return (i - 1) >> 1;
    }

    /**
     * @brief Computes the left child position in the heap.
     * @param i Element index.
     * @return Computed unsigned int.
     */
    unsigned int Left(unsigned int i) {
        return (i << 1) + 1;
    }

    /**
     * @brief Computes the right child position in the heap.
     * @param i Element index.
     * @return Right.
     */
    unsigned int Right(unsigned int i) {
        return (i << 1) + 2;
    }

    /**
     * @brief Instance of HeapInterface.
     */
    HeapInterface interface_;
};
}

#endif

/**
 * @file pp-pool-allocator.h
 * @brief Adapts a pool allocator to the standard container allocator interface.
 */

#ifndef TSCC_PP_POOL_ALLOCATOR_H
#define TSCC_PP_POOL_ALLOCATOR_H

#include "pp-pool-alloc.h"

namespace XOS::TSCC::PP {

/**
 * @brief Adapts a pool allocator to the standard container allocator interface.
 * @tparam T Stored element type.
 */
template <typename T>
class PoolAllocator {
public:

    /**
     * @brief Unsigned count of elements or bytes accepted by the allocator or container.
     */
    typedef size_t size_type;

    /**
     * @brief Signed difference between two container positions.
     */
    typedef ptrdiff_t difference_type;

    /**
     * @brief Mutable pointer to one allocated element.
     */
    typedef T* pointer;

    /**
     * @brief Read-only pointer to one allocated element.
     */
    typedef const T* const_pointer;

    /**
     * @brief Mutable reference to one element.
     */
    typedef T& reference;

    /**
     * @brief Read-only reference to one element.
     */
    typedef const T& const_reference;

    /**
     * @brief Element type constructed in the backing pool.
     */
    typedef T value_type;

    /**
     * @brief Returns the address of an existing object without allocating storage.
     *
     * @param x Existing object whose address is returned without allocating or copying.
     * @return Address of x with the corresponding const qualification.
     */
    pointer address(reference x) const {
        return &x;
    }

    /**
     * @brief Returns the address of an existing object without allocating storage.
     *
     * @param x Existing object whose address is returned without allocating or copying.
     * @return Address of x with the corresponding const qualification.
     */
    const_pointer address(const_reference x) const {
        return &x;
    }

    /**
     * @brief Binds this container allocator to the supplied pool or the current thread pool.
     */
    PoolAllocator() : allocator_(GetThreadPoolAllocator()) {
    }

    /**
     * @brief Binds this container allocator to the supplied pool or the current thread pool.
     *
     * @param a Borrowed pool or allocator whose backing pool is shared; it must outlive this
     * adapter and its allocations.
     */
    PoolAllocator(TPoolAllocator& a) : allocator_(a) {
    }

    /**
     * @brief Binds this container allocator to the supplied pool or the current thread pool.
     *
     * @param p Borrowed pool or allocator whose backing pool is shared; it must outlive this
     * adapter and its allocations.
     */
    PoolAllocator(const PoolAllocator<T>& p) : allocator_(p.allocator_) {
    }

    /**
     * @brief Binds this container allocator to the supplied pool or the current thread pool.
     *
     * @tparam Other Element type of the allocator being converted.
     * @param p Borrowed pool or allocator whose backing pool is shared; it must outlive this
     * adapter and its allocations.
     */
    template <class Other>
    PoolAllocator(const PoolAllocator<Other>& p) : allocator_(p.GetAllocator()) {
    }

    /**
     * @brief Allocates element storage from the backing pool without constructing objects.
     *
     * @param n Number of T elements to reserve; the byte count must fit size_t.
     * @return Pool-owned storage, or null if the underlying pool allocation fails; individual
     * blocks must not be freed.
     */
    pointer allocate(size_type n) {
        return reinterpret_cast<pointer>(GetAllocator().Allocate(n * sizeof(T)));
    }

    /**
     * @brief Allocates element storage from the backing pool without constructing objects.
     *
     * @param n Number of T elements to reserve; the byte count must fit size_t.
     * @param hint Unused allocation locality hint; retained for standard allocator compatibility.
     * @return Pool-owned storage, or null if the underlying pool allocation fails; individual
     * blocks must not be freed.
     */
    pointer allocate(size_type n, const void* hint) {
        return reinterpret_cast<pointer>(GetAllocator().Allocate(n * sizeof(T)));
    }

    /**
     * @brief Accepts standard allocator deallocation without freeing individual pool storage.
     *
     * @param memory Pointer accepted for allocator compatibility; no individual storage is
     * reclaimed.
     * @param count Element count accepted for allocator compatibility; ignored.
     */
    void deallocate(void* memory, size_type count) {
    }

    /**
     * @brief Accepts standard allocator deallocation without freeing individual pool storage.
     *
     * @param memory Pointer accepted for allocator compatibility; no individual storage is
     * reclaimed.
     * @param count Element count accepted for allocator compatibility; ignored.
     */
    void deallocate(pointer memory, size_type count) {
    }

    /**
     * @brief Allocates raw bytes from the pool for legacy container compatibility.
     *
     * @param n Requested payload byte count, excluding debug tracking and guard regions.
     * @return Pool-owned storage, or null if the underlying pool allocation fails; individual
     * blocks must not be freed.
     */
    pointer _Charalloc(size_t n) {
        return reinterpret_cast<pointer>(GetAllocator().Allocate(n));
    }

    /**
     * @brief Copy-constructs one object at a previously allocated address.
     *
     * @param p Non-null address of suitably aligned storage for one T object.
     * @param val Value copied into newly constructed elements.
     */
    void construct(pointer p, const T& val) {
        new ((void*)p) T(val);
    }

    /**
     * @brief Runs one object destructor without reclaiming its pool storage.
     *
     * @param p Non-null address of a live T object whose destructor is invoked.
     */
    void destroy(pointer p) {
        p->T::~T();
    }

    /**
     * @brief Compares backing-pool identity for allocator compatibility.
     *
     * @param rhs Allocator whose backing-pool identity is compared with this allocator.
     * @return True if both operands refer to the same pool; false otherwise.
     */
    bool operator==(const PoolAllocator& rhs) const {
        return &GetAllocator() == &rhs.GetAllocator();
    }

    /**
     * @brief Compares backing-pool identity for allocator compatibility.
     *
     * @param rhs Allocator whose backing-pool identity is compared with this allocator.
     * @return True if both operands refer to different pools; false otherwise.
     */
    bool operator!=(const PoolAllocator& rhs) const {
        return &GetAllocator() != &rhs.GetAllocator();
    }

    /**
     * @brief Returns the largest representable element count for an allocation.
     *
     * @return Maximum element count representable without overflowing a byte-size calculation.
     */
    size_type max_size() const {
        return static_cast<size_type>(-1) / sizeof(T);
    }

    /**
     * @brief Returns the largest representable element count for an allocation.
     *
     * @param size Positive element byte size used to calculate the maximum element count.
     * @return Maximum element count representable without overflowing a byte-size calculation.
     */
    size_type Max_size(int size) const {
        return static_cast<size_type>(-1) / size;
    }

    /**
     * @brief Returns the pool to which this allocator adapter is bound.
     *
     * @return Borrowed reference to the backing pool; no ownership is transferred.
     */
    TPoolAllocator& GetAllocator() const {
        return allocator_;
    }

    /**
     * @brief Binds a copied container allocator to the currently active thread pool.
     *
     * @return Allocator bound to the currently selected thread pool.
     */
    PoolAllocator select_on_container_copy_construction() const {
        return PoolAllocator{};
    }

protected:

    /**
     * @brief Leaves the bound pool unchanged; assignment intentionally does not propagate
     * allocators.
     *
     * @param other Borrowed pool or allocator whose backing pool is shared; it must outlive this
     * adapter and its allocations.
     * @return Reference to this object; the allocator binding is unchanged.
     */
    PoolAllocator& operator=(const PoolAllocator& other) {
        return *this;
    }

    /**
     * @brief Borrowed pool used by this standard-container allocator adapter.
     */
    TPoolAllocator& allocator_;
};

}  // namespace XOS::TSCC::PP

#endif

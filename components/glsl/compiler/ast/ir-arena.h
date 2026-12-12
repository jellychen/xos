/**
 * @file ir-arena.h
 * @brief Allocates stable AST addresses from reusable request pages.
 */

#ifndef GLSL_IR_ARENA_H
#define GLSL_IR_ARENA_H

#include <cstddef>
#include <limits>
#include <memory>
#include <memory_resource>
#include <new>
#include <type_traits>
#include <utility>

namespace GLSL {

class IrConstant;
class IrConstantArray;
class IrConstantUnion;
struct IrArenaPage;
struct IrArenaCleanupBlock;
struct IrType;

/**
 * @brief Bump allocator with reverse-order cleanup for nodes that own external storage.
 */
class IrArena final : private std::pmr::memory_resource {
public:

    /**
     * @brief Starts with no pages. A page is allocated only when the first object needs it.
     */
    IrArena() noexcept = default;

    /**
     * @brief Destroys live payloads and frees the retained pages.
     */
    ~IrArena() override;

    IrArena(const IrArena&)            = delete;
    IrArena& operator=(const IrArena&) = delete;

    /**
     * @brief Ends the lifetime of the current tree and rewinds reusable pages.
     */
    void Reset() noexcept;

    /**
     * @brief Destroys live objects and returns all retained pages to the allocator.
     */
    void Release() noexcept;

    /**
     * @brief Returns the number of heap pages retained by the parser.
     * @return Number of page allocations currently owned by this arena.
     */
    std::size_t PageCount() const noexcept {
        return page_count_;
    }

    /**
     * @brief Supplies the same arena pages to variable-length parser metadata.
     * @return Resource valid for the lifetime of this arena.
     */
    std::pmr::memory_resource* Resource() noexcept {
        return this;
    }

    /**
     * @brief Constructs one stable object and registers cleanup only when necessary.
     * @tparam T Concrete object type. Its alignment must fit the platform's ordinary allocation.
     * @tparam Args Constructor argument types.
     * @param args Arguments forwarded into the object.
     * @return Object valid until the next Reset or arena destruction.
     */
    template <typename T, typename... Args>
    T* Make(Args&&... args) {
        static_assert(alignof(T) <= alignof(std::max_align_t));
        auto* memory = Allocate(sizeof(T), alignof(T));
        auto* object = ::new (memory) T(std::forward<Args>(args)...);
        if constexpr (!std::is_trivially_destructible_v<T>) {
            try {
                RegisterCleanup(
                    object, [](void* address) noexcept { static_cast<T*>(address)->~T(); });
            } catch (...) {
                object->~T();
                throw;
            }
        }
        return object;
    }

    /**
     * @brief Constructs a typed constant and retains its existing component storage.
     * @param type Result type before attaching the constant.
     * @param values Shared component handle or a range that outlives this arena node.
     * @return Constant node valid until the next Reset.
     */
    IrConstantUnion* MakeConstant(const IrType& type, const IrConstantArray& values);

    /**
     * @brief Places a typed constant and copies of its components in one arena allocation.
     * @param type Result type before attaching the constant.
     * @param values Source range containing count initialized components.
     * @param count Number of components to copy.
     * @return Constant node with contiguous arena-owned values.
     */
    IrConstantUnion* MakeConstant(const IrType& type, const IrConstant* values, std::size_t count);

    /**
     * @brief Places a typed scalar and a copy of its payload in one arena allocation.
     * @param type Result type before attaching the constant.
     * @param value Scalar payload to copy.
     * @return Constant node with independently writable arena-owned scalar storage.
     */
    IrConstantUnion* MakeConstant(const IrType& type, const IrConstant& value) {
        return MakeConstant(type, &value, 1);
    }

    /**
     * @brief Copies a nonempty contiguous range of trivially destructible values.
     * @tparam T Range element type.
     * @param values Source range.
     * @param count Number of elements.
     * @return Arena payload with exactly enough storage for the copied values.
     */
    template <typename T>
    T* Copy(const T* values, std::size_t count) {
        auto* storage = ArrayStorage<T>(count);
        std::uninitialized_copy_n(values, count, storage);
        return storage;
    }

    /**
     * @brief Reserves raw space for a contiguous array of trivially copyable elements.
     * @tparam T Range element type.
     * @param count Number of elements to reserve.
     * @return Uninitialized storage that the caller must populate before reading.
     */
    template <typename T>
    T* ArrayStorage(std::size_t count) {
        static_assert(std::is_trivially_copyable_v<T> && alignof(T) <= alignof(std::max_align_t));
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        return static_cast<T*>(Allocate(sizeof(T) * count, alignof(T)));
    }

private:

    /**
     * @brief Reserves storage for a container's elements.
     * @param bytes Container allocation size.
     * @param alignment Required element alignment.
     * @return Stable allocation reclaimed at Reset.
     */
    void* do_allocate(std::size_t bytes, std::size_t alignment) override;

    /**
     * @brief Leaves released container storage available for bulk reclamation.
     * @param address Former container storage.
     * @param bytes Size originally allocated for the container.
     * @param alignment Alignment originally requested.
     */
    void do_deallocate(void* address, std::size_t bytes, std::size_t alignment) override;

    /**
     * @brief Checks whether allocations have the same lifetime and owner.
     * @param other Resource to compare.
     * @return Whether both interfaces refer to this arena.
     */
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override;

    /**
     * @brief Reserves aligned bytes without invoking a constructor.
     * @param bytes Allocation size.
     * @param alignment Power-of-two alignment.
     * @return Stable storage in the current or a new page.
     */
    void* Allocate(std::size_t bytes, std::size_t alignment);

    /**
     * @brief Links one successfully constructed object for reverse-order cleanup.
     * @param address Constructed object.
     * @param destroy Concrete destructor callback.
     */
    void RegisterCleanup(void* address, void (*destroy)(void*) noexcept);

    /**
     * @brief First reusable page in allocation order.
     */
    IrArenaPage* head_ = nullptr;

    /**
     * @brief Current page receiving bump allocations.
     */
    IrArenaPage* page_ = nullptr;

    /**
     * @brief Most recent batch of successfully constructed nontrivial objects.
     */
    IrArenaCleanupBlock* cleanup_ = nullptr;

    /**
     * @brief Offset within the active page payload.
     */
    std::size_t used_ = 0;

    /**
     * @brief Retained page count for measuring allocation pressure.
     */
    std::size_t page_count_ = 0;
};

}

#endif

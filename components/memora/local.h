/**
 * @file local.h
 * @brief Typed local roots, allocation and strong-field barriers.
 */

#ifndef COMPONENTS_MEMORA_LOCAL_H
#define COMPONENTS_MEMORA_LOCAL_H

#include "box.h"
#include "field.h"
#include "parallel-marker.h"
#include "thread.h"

#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>

namespace XOS::Memora {

/**
 * @brief Move-only root on the creating thread. Its attachment must outlive it.
 */
template <typename T>
class Local final {
public:

    /**
     * @brief Creates a null root without registering a slot.
     */
    Local() noexcept = default;

    /**
     * @brief Transfers protection without introducing a safepoint.
     * @param other Local from the same running thread.
     */
    Local(Local&& other) noexcept {
        Take(other);
    }

    /**
     * @brief Replaces the current root with an existing one.
     * @param other Root on this thread.
     * @return This handle.
     */
    Local& operator=(Local&& other) noexcept {
        if (this != &other) {
            Reset();
            Take(other);
        }
        return *this;
    }

    /**
     * @brief Releases this root. Its target may be reclaimed in a future cycle.
     */
    ~Local() {
        Reset();
    }

    /**
     * @brief Allocates an explicitly described type. Constructors cannot poll or reenter the heap.
     * @param thread Owning active attachment.
     * @param args Value constructor arguments.
     * @return A rooted value or an empty handle on allocation failure.
     * @throws Propagates constructor exceptions with the slot uncommitted.
     * @details Example: auto root = Local<Node>::Make(thread);
     */
    template <typename... Args>
    [[nodiscard]] static Local Make(Thread& thread, Args&&... args) {
        thread.Poll();
        return Local(thread, Allocate(thread, std::forward<Args>(args)...));
    }

    /**
     * @brief Checks whether a target is protected.
     * @return True for a nonempty local.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return thread_ != nullptr;
    }

    /**
     * @brief Borrows the payload until this root is released. Synchronize ordinary data separately.
     * @return Non-owning pointer on the managed thread.
     */
    [[nodiscard]] T* operator->() const noexcept {
        Check();
        return &static_cast<Detail::Box<T>*>(root_.cell_)->value_;
    }

    /**
     * @brief Borrows a scalar or object while this local stays rooted and active.
     * @return Reference with the same lifetime constraints as operator->.
     */
    [[nodiscard]] T& operator*() const noexcept {
        return *operator->();
    }

    /**
     * @brief Creates an independent root on this thread.
     * @return A second local protecting the same target.
     */
    [[nodiscard]] Local Clone() const noexcept {
        Check();
        return Local(*thread_, root_.cell_);
    }

    /**
     * @brief Removes the root before the next snapshot.
     */
    void Reset() noexcept {
        if (thread_) {
            thread_->CheckActive();

            /*
             * A temporary local usually leaves first. The sentinel is its known predecessor, so the
             * common path avoids reloading both links from a recently written stack entry.
             */
            auto& head = thread_->roots_;
            if (head.next_ == &root_) {
                head.next_             = root_.next_;
                root_.next_->previous_ = &head;

                /*
                 * Restore the detached state before reuse or assignment to a field.
                 */
                root_.previous_ = &root_;
                root_.next_     = &root_;
                root_.cell_     = nullptr;
            } else {
                /*
                 * Moved handles and containers may release an older root first.
                 */
                root_.Unlink();
            }
            thread_ = nullptr;
        }
    }

    /**
     * @brief Creates a copyable owner suitable for capture by another thread.
     * @return Shared persistent root, or null for an empty local.
     * @throws std::bad_alloc if allocating the shared handle fails.
     */
    [[nodiscard]] std::shared_ptr<Handle<T, false>> Share() const {
        if (!thread_) {
            return {};
        }
        return std::make_shared<Handle<T, false>>(*this);
    }

    /**
     * @brief Observes a nonempty root without retaining the target.
     * @return Stationary weak handle for later promotion with Lock.
     */
    [[nodiscard]] Handle<T, true> Weaken() const noexcept {
        return Handle<T, true>(*this);
    }

    /**
     * @brief Reads the only reference field of this object.
     * @param index Slot within the field, zero by default.
     * @return Protected child or an empty local.
     */
    [[nodiscard]] auto Get(std::size_t index = 0) const noexcept {
        return Load(OnlyField(), index);
    }

    /**
     * @brief Copies an immutable numeric or enum member without creating a temporary root.
     * @param member Data member of the child reached through the sole reference field.
     * @param index Slot within the field, zero by default.
     * @return The observed value or nullopt for an empty slot.
     */
    template <typename U, typename V>
        requires(std::is_arithmetic_v<V> || std::is_enum_v<V>)
    [[nodiscard]] std::optional<std::remove_cv_t<V>> Read(V U::* member, std::size_t index = 0)
        const noexcept {
        return ReadMember(OnlyField(), member, index);
    }

    /**
     * @brief Updates the only reference field with an existing local.
     * @param target Same-thread root or empty handle.
     * @param index Slot within the field, zero by default.
     */
    template <typename U>
    void Set(const Local<U>& target, std::size_t index = 0) const noexcept {
        Store(OnlyField(), target, index);
    }

    /**
     * @brief Clears the only reference field.
     * @param index Slot within the field, zero by default.
     */
    void Clear(std::size_t index = 0) const noexcept {
        Clear(OnlyField(), index);
    }

    /**
     * @brief Constructs and publishes a new child in slot zero of the only field.
     * @param args Child constructor arguments.
     * @return False on allocation failure, preserving the prior reference.
     * @throws Propagates constructor errors without changing the field.
     */
    template <typename... Args>
    [[nodiscard]] bool Emplace(Args&&... args) const {
        return Construct(0, std::forward<Args>(args)...);
    }

    /**
     * @brief Constructs and publishes a new child in an indexed slot of the only field.
     * @param index Slot within the field.
     * @param args Child constructor arguments.
     * @return False on allocation failure, preserving the prior reference.
     * @throws Propagates constructor errors without changing the field.
     */
    template <typename... Args>
    [[nodiscard]] bool EmplaceAt(std::size_t index, Args&&... args) const {
        return Construct(index, std::forward<Args>(args)...);
    }

    /**
     * @brief Loads and roots a field as a single operation with respect to safepoints.
     * @param member Declared member of this payload.
     * @param index Slot within the fixed array.
     * @return New local on this thread or an empty handle.
     */
    template <typename U, std::size_t N, typename Owner>
        requires std::is_same_v<T, Owner>
    [[nodiscard]] Local<U> Load(Field<U, N> Owner::* member, std::size_t index = 0) const noexcept {
        /*
         * Root the observed value before allowing the thread to park.
         */
        auto* target = Slot(member, index).load(std::memory_order_acquire);
        return Local<U>(*thread_, target);
    }

    /**
     * @brief Replaces a strong edge and protects the exact overwritten target.
     * @param member Declared member of this payload.
     * @param target Root from the same attachment or an empty value.
     * @param index Slot within the fixed array.
     */
    template <typename U, std::size_t N, typename Owner>
        requires std::is_same_v<T, Owner>
    void Store(Field<U, N> Owner::* member, const Local<U>& target, std::size_t index = 0)
        const noexcept {
        if (target.thread_ && target.thread_ != thread_) [[unlikely]] {
            std::abort();
        }
        Write(Slot(member, index), target.root_.cell_);
    }

    /**
     * @brief Removes a strong edge with the same barrier as Store.
     * @param member Declared member of this payload.
     * @param index Slot within the fixed array.
     */
    template <typename U, std::size_t N, typename Owner>
        requires std::is_same_v<T, Owner>
    void Clear(Field<U, N> Owner::* member, std::size_t index = 0) const noexcept {
        Write(Slot(member, index), nullptr);
    }

private:

    template <typename U>
    friend class Local;
    friend class Thread;
    template <typename U>
    friend class Batch;
    template <typename U, bool WeakReference>
    friend class Handle;

    /**
     * @brief Nullable owner and stable intrusive root for this stack object.
     */
    Thread*      thread_ = nullptr;
    Detail::Root root_;

    /**
     * @brief Finds a typed page with at least one contiguous free position.
     * @param thread Active allocation context that may park on refill.
     * @return Exclusive page or null after a budget failure.
     */
    static Detail::Span* AcquirePage(Thread& thread) noexcept {
        /*
         * Homogeneous cache hits avoid both the heap gate and a shared counter.
         */
        auto* page = thread.cache_[0];
        if (!page || page->layout_ != &layout_ || page->cursor_ == page->end_) [[unlikely]] {
            page = thread.Refill(layout_);
        }
        return page;
    }

    /**
     * @brief Allocates after a safepoint. The caller must root or publish before polling again.
     * @param thread Active allocating thread.
     * @param args Forwarded value arguments.
     * @return Fresh, unrooted cell or null after a failed retry.
     * @throws Propagates constructor errors without committing a slot.
     */
    template <typename... Args>
    static Detail::Cell* Allocate(Thread& thread, Args&&... args) {
        static_assert(
            !std::is_pointer_v<T> && !std::is_reference_v<T>,
            "Allocate the value type, not a borrowed pointer");
        static_assert(
            std::is_trivially_destructible_v<T>, "Managed values must be trivially destructible");
#if !defined(__cpp_exceptions) && !defined(_CPPUNWIND)
        static_assert(std::is_nothrow_constructible_v<T, Args...>);
#endif

        /*
         * A refill may park before the construction transaction begins.
         */
        auto* page = AcquirePage(thread);
        if (!page) [[unlikely]] {
            return nullptr;
        }

        /*
         * No safepoint separates the constructor, commit and root installation.
         */
        thread.state_ = Thread::State::BUSY;

        /*
         * Restore the attachment after an exception without committing the slot.
         */
        const auto finish = [](Thread* owner) noexcept { owner->state_ = Thread::State::ACTIVE; };
        std::unique_ptr<Thread, decltype(finish)> transaction(&thread, finish);
        auto* storage = page->storage_ + page->cursor_ * sizeof(Detail::Box<T>);
        auto* box     = ::new (storage) Detail::Box<T>(page, std::forward<Args>(args)...);
#if MEMORA_EXPLICIT_INDEX
        box->index_ = page->cursor_;
#endif
        page->Commit();
        return box;
    }

    /**
     * @brief Selects the sole managed member for shorthand access.
     * @return Pointer to the unique Field member.
     */
    static consteval auto OnlyField() {
        static_assert(
            std::tuple_size_v<decltype(T::Fields())> == 1,
            "Use Load, Store or Clear with a member pointer for multi-field types");
        return std::get<0>(T::Fields());
    }

    /**
     * @brief Matches the member owner to the actual child type before reading a scalar.
     * @param field Declared reference array.
     * @param member Numeric member unaffected by simultaneous user writes.
     * @param index Checked array position.
     * @return Copy of the field value, or nullopt if the edge is empty.
     */
    template <typename U, std::size_t N, typename Owner, typename V>
        requires std::is_same_v<T, Owner>
    [[nodiscard]] std::optional<std::remove_cv_t<V>>
    ReadMember(Field<U, N> Owner::* field, V U::* member, std::size_t index) const noexcept {
        if (!member) [[unlikely]] {
            std::abort();
        }

        /*
         * No callback, allocation or safepoint is allowed between the acquire load
         * and this scalar copy. Mark termination cannot pass a running thread.
         */
        auto* child = Slot(field, index).load(std::memory_order_acquire);
        if (!child) {
            return std::nullopt;
        }
        return static_cast<Detail::Box<U>*>(child)->value_.*member;
    }

    /**
     * @brief Receives the declared field as a compile-time member and resolves its target type.
     * @param index Checked slot within the field.
     * @param args Child constructor arguments.
     * @return True on publication or false if allocation fails.
     * @throws Propagates child construction errors before publication.
     */
    template <typename... Args>
    bool Construct(std::size_t index, Args&&... args) const {
        /*
         * The rooted owner and its slot stay at fixed addresses during a refill.
         */
        constexpr auto kMember = OnlyField();
        using Child = typename std::remove_cvref_t<decltype(std::declval<T&>().*kMember)>::Target;
        auto& slot  = Slot(kMember, index);
        auto* cell  = Local<Child>::Allocate(*thread_, std::forward<Args>(args)...);
        if (!cell) [[unlikely]] {
            return false;
        }

        /*
         * Publish before any intervening safepoint.
         */
        Write(slot, cell);
        return true;
    }

    /**
     * @brief Registers a target without allocating or polling.
     * @param thread Active receiving thread.
     * @param cell Nullable observed value.
     */
    Local(Thread& thread, Detail::Cell* cell) noexcept {
        if (cell) {
            thread_ = &thread;
            root_.Link(thread.roots_, cell);
        }
    }

    /**
     * @brief Rejects null dereferences and native access.
     */
    void Check() const noexcept {
        if (!thread_) [[unlikely]] {
            std::abort();
        }
        thread_->CheckActive();
    }

    /**
     * @brief Relinks an existing root on its original thread.
     * @param other Source that becomes empty.
     */
    void Take(Local& other) noexcept {
        if (other.thread_) {
            other.Check();
            thread_ = other.thread_;
            root_.Link(thread_->roots_, other.root_.cell_);
            other.Reset();
        }
    }

    /**
     * @brief Compares a declared member with a candidate of potentially different type.
     * @param member Requested member.
     * @param candidate One entry in the descriptor.
     * @return True only for an identical member pointer.
     */
    template <typename A, typename B>
    static constexpr bool Matches(A member, B candidate) noexcept {
        if constexpr (std::is_same_v<A, B>) {
            return member == candidate;
        }
        return false;
    }

    /**
     * @brief Selects an embedded atomic slot without exposing it to application code.
     * @param member Pointer to a managed field.
     * @param index Checked slot index.
     * @return Borrowed slot within this object's lifetime.
     */
    template <typename U, std::size_t N, typename Owner>
        requires std::is_same_v<T, Owner>
    std::atomic<Detail::Cell*>& Slot(Field<U, N> Owner::* member, std::size_t index)
        const noexcept {
        /*
         * Reject omitted fields before they can hide a live reference.
         */
        constexpr auto kFields  = T::Fields();
        const bool     declared = std::apply(
            [member](auto... entries) { return (Matches(member, entries) || ...); }, kFields);
        if (!member || !declared || index >= N) [[unlikely]] {
            std::abort();
        }
        if (!thread_) [[unlikely]] {
            std::abort();
        }
        thread_->Poll();
        return (static_cast<Detail::Box<T>*>(root_.cell_)->value_.*member).cells_[index];
    }

    /**
     * @brief Uses a release store outside marking and a deletion barrier inside it.
     * @param slot Rooted owner's atomic slot.
     * @param target New target protected by a live root, or null.
     */
    void Write(std::atomic<Detail::Cell*>& slot, Detail::Cell* target) const noexcept {
#if !MEMORA_SINGLE_THREAD

        /*
         * Only concurrent marking can overlap deletion of a snapshot edge.
         */
        if (thread_->IsMarking()) [[unlikely]] {
            thread_->Remember(slot.exchange(target, std::memory_order_acq_rel));
            return;
        }
#endif
        slot.store(target, std::memory_order_release);
    }

    /**
     * @brief Visits the exact fields declared by the payload type.
     * @param marker Current tracing state.
     * @param storage Beginning of a live box.
     */
    template <typename Visitor>
    static void Scan(Visitor& marker, std::byte* storage) noexcept {
        /*
         * No user code runs during tracing. The member list is compile-time data.
         */
        auto&          value   = std::launder(reinterpret_cast<Detail::Box<T>*>(storage))->value_;
        constexpr auto kFields = T::Fields();
        std::apply([&](auto... members) { (Visit(marker, value.*members), ...); }, kFields);
    }

#if !MEMORA_SINGLE_THREAD

    /**
     * @brief Resolves the complete box through a typed downcast from its base.
     * @param marker Private visitor processing a discovered child.
     * @param cell Marked child with the matching payload layout.
     */
    static void ScanCell(Detail::ParallelMarker& marker, Detail::Cell* cell) noexcept {
        Scan(marker, reinterpret_cast<std::byte*>(static_cast<Detail::Box<T>*>(cell)));
    }
#endif

    /**
     * @brief Visits every fixed slot without relying on mutable application bounds.
     * @param marker Current tracing state.
     * @param field Embedded strong slots.
     */
    template <typename Visitor, typename U, std::size_t N>
    static void Visit(Visitor& marker, const Field<U, N>& field) noexcept {
        for (const auto& slot : field.cells_) {
            marker.Shade(slot.load(std::memory_order_acquire));
        }
    }

    /**
     * @brief Infers plain copyable leaves and requires a descriptor for noncopyable types.
     * @return One immutable descriptor shared by every constructor overload.
     */
    static consteval Detail::Layout Describe() {
        /*
         * Leaf pages never enter the scan work list.
         */
        if constexpr (requires { T::Fields(); }) {
            constexpr auto kCount = std::tuple_size_v<decltype(T::Fields())>;
            if constexpr (kCount > 0) {
                return {
                    sizeof(Detail::Box<T>),
                    alignof(Detail::Box<T>),
                    std::apply(
                        [](auto... fields) {
                            return (
                                std::extent_v<decltype((std::declval<T&>().*fields).cells_)> + ...);
                        },
                        T::Fields()),
                    &Scan<Detail::Marker>,
#if MEMORA_SINGLE_THREAD
                    nullptr,
                    nullptr
#else
                    &Scan<Detail::ParallelMarker>,
                    &ScanCell
#endif
                };
            }
        } else {
            static_assert(
                std::is_trivially_copy_constructible_v<T>,
                "Declare managed references with MEMORA_FIELDS(&Type::field_) or MEMORA_FIELDS() "
                "for a leaf");
        }
        return {sizeof(Detail::Box<T>), alignof(Detail::Box<T>), 0, nullptr, nullptr, nullptr};
    }

    /**
     * @brief Static type identity also serves as the allocation cache key.
     */
    static inline constexpr Detail::Layout layout_ = Describe();
};

}

#endif

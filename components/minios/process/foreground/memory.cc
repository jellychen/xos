/**
 * @file memory.cc
 * @brief Shared pages, open descriptions and name lifetime for foreground processes.
 */

#include "process/foreground/memory.h"

#include "process/foreground-image.h"
#include "process/foreground/memory-view.h"

#include "abi/file.h"
#include "abi/syscall.h"
#include "arch/foreground.h"
#include "kernel/frame-allocator.h"
#include "kernel/text.h"
#include "user/include/sys/stat.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * Object offsets and user aliases always advance in native page units.
 */
constexpr size_t kBytes = kForegroundPageBytes;

/*
 * Only the foreground trap owner mutates these lists and reference counts.
 * A retired wait identity must never be recycled while a waiter may still exist.
 */
constinit KernelObjectPool<ForegroundSharedPage> g_pages;
constinit uint64_t                               g_nextPage = 1;

#if MINIOS_MODULE_named_memory
/**
 * @brief Names, open descriptions and page reservations independently retain an object.
 */
struct Region {
    /**
     * @brief Next object still reachable by name.
     */
    Region* next_;

    /**
     * @brief First page in ascending offset order, null for an empty object.
     */
    ForegroundSharedPage* pages_;

    /**
     * @brief Shared and private reservations retained even when a resize removes all frames.
     */
    ForegroundMemoryView* views_;

    /**
     * @brief Byte length visible through fstat, reads and seek.
     */
    size_t length_;

    /**
     * @brief Open descriptions, excluding descriptor duplicates and mapped aliases.
     */
    unsigned opens_;

    /**
     * @brief Identity shared by independent opens until the name is detached.
     */
    unsigned inode_;

    /**
     * @brief File type and creation permissions.
     */
    unsigned mode_;

    /**
     * @brief Namespace entry, cleared by unlink even if descriptions remain live.
     */
    char name_[64];
};

/*
 * Detached names leave this list immediately. Existing views continue to
 * follow the old object even if an unrelated object reuses its name.
 */
constinit KernelObjectPool<Region>               g_regions;
constinit KernelObjectPool<ForegroundMemoryView> g_views;
constinit Region*                                g_names     = nullptr;
constinit unsigned                               g_nextInode = 1;

/**
 * @brief Removes storage ownership without touching any live image references.
 * @param page Head of a detached suffix.
 */
void DropPages(ForegroundSharedPage* page) noexcept {
    while (page) {
        auto* next  = page->next_;
        page->next_ = nullptr;
        ReleaseSharedPage(*page);
        page = next;
    }
}

/**
 * @brief Reclaims a detached object once its last description and mapping are gone.
 * @param region Object whose name, descriptor or reservation has just been removed.
 */
void Collect(Region& region) noexcept {
    if (!region.opens_ && !region.name_[0] && !region.views_) {
        DropPages(region.pages_);
        g_regions.Destroy(region);
    }
}

/**
 * @brief Resolves a live backend handle owned by the foreground trap handler.
 * @param object Opaque VFS reference.
 * @return Its mutable region.
 */
Region& Object(const void* object) noexcept {
    return *static_cast<Region*>(const_cast<void*>(object));
}

/**
 * @brief Reads the current extent, including changes through independent opens.
 * @param object Live region.
 * @return Visible length in bytes.
 */
size_t Length(const void* object) noexcept {
    return Object(object).length_;
}

/**
 * @brief Releases one open description after its last alias closes.
 * @param object Live region.
 */
void Close(const void* object) noexcept {
    auto& region = Object(object);
    --region.opens_;
    Collect(region);
}

/**
 * @brief Locates a byte's backing frame in a validated extent.
 * @param region Live object.
 * @param offset Byte within the extent.
 * @return Page containing the byte.
 */
ForegroundSharedPage* FindPage(Region& region, size_t offset) noexcept {
    auto* page = region.pages_;
    for (size_t skip = offset / kBytes; skip; --skip) {
        page = page->next_;
    }
    return page;
}

/**
 * @brief Reserves a page independently of the lifetime of its current frame.
 * @param image Window under construction.
 * @param index Unused page slot.
 * @param region Object held through a descriptor or a parent reservation.
 * @param offset Aligned object byte offset.
 * @param shared Whether the mapping follows shared writes.
 * @param snapshot Optional parent's private bytes, including any private modifications.
 * @return True if both the reservation and any needed frame have been acquired.
 */
bool BindView(
    ForegroundImage& image,
    unsigned         index,
    Region&          region,
    size_t           offset,
    bool             shared,
    uintptr_t        snapshot) noexcept {
    auto* view = g_views.Create();
    if (!view) {
        return false;
    }
    if (offset < region.length_) {
        auto* source = FindPage(region, offset);
        if (shared) {
            ++source->references_;
            image.shared_[index] = source;
            image.frames_[index] = source->frame_;
        } else {
            const auto frame = ClaimKernelFrame();
            if (!frame) {
                g_views.Destroy(*view);
                return false;
            }
            const size_t left  = region.length_ - offset;
            const size_t bytes = snapshot || left >= kBytes ? kBytes : left;
            __builtin_memcpy(
                reinterpret_cast<void*>(frame),
                reinterpret_cast<const void*>(snapshot ? snapshot : source->frame_),
                bytes);
            if (bytes < kBytes) {
                __builtin_memset(reinterpret_cast<void*>(frame + bytes), 0, kBytes - bytes);
            }
            image.frames_[index] = frame;
        }
    }

    view->image_  = &image;
    view->index_  = index;
    view->shared_ = shared;
    view->offset_ = offset;
    view->object_ = &region;
    view->link_   = &region.views_;
    view->next_   = region.views_;
    if (view->next_) {
        view->next_->link_ = &view->next_;
    }
    region.views_       = view;
    image.views_[index] = view;
    return true;
}

/**
 * @brief Stages private snapshots for pages that become accessible on growth.
 * @param region Object whose affected views are quiescent.
 * @param length New length in bytes.
 * @return False after returning every provisional frame on allocation failure.
 */
bool PrepareGrowth(Region& region, size_t length) noexcept {
    for (auto* view = region.views_; view; view = view->next_) {
        if (view->shared_ || view->offset_ >= length || view->image_->frames_[view->index_]) {
            continue;
        }
        view->pending_ = ClaimKernelFrame();
        if (!view->pending_) {
            for (auto* prior = region.views_; prior != view; prior = prior->next_) {
                if (prior->pending_) {
                    ReleaseKernelFrame(prior->pending_);
                    prior->pending_ = 0;
                }
            }
            return false;
        }
        __builtin_memset(reinterpret_cast<void*>(view->pending_), 0, kBytes);
    }
    return true;
}

/**
 * @brief Removes stale translations before releasing frames and restores newly backed pages.
 * @param region Resized object with all new frames acquired.
 * @param length Committed extent in bytes.
 * @param active The only image with installed user translations.
 */
void RefreshViews(Region& region, size_t length, ForegroundImage& active) noexcept {
    for (auto* view = region.views_; view; view = view->next_) {
        auto&          image = *view->image_;
        const unsigned index = view->index_;
        auto&          frame = image.frames_[index];
        auto*&         owner = image.shared_[index];
        if (view->offset_ >= length) {
            if (!frame) {
                continue;
            }
            if (&image == &active) {
                SetForegroundPage(index, 0, false, false);
            }
            if (owner) {
                ReleaseSharedPage(*owner);
                owner = nullptr;
            } else {
                ReleaseKernelFrame(frame);
            }
            frame = 0;
            image.locked_ &= ~(uint32_t{1} << index);
            continue;
        }
        if (frame) {
            continue;
        }

        if (view->shared_) {
            owner = FindPage(region, view->offset_);
            ++owner->references_;
            frame = owner->frame_;
        } else {
            frame          = view->pending_;
            view->pending_ = 0;
        }
        if (&image == &active && !image.hidden_[index]) {
            SetForegroundPage(index, frame, image.writable_[index], false);
        }
    }
}

/**
 * @brief Extends transactionally or detaches pages beyond the new end.
 * @param object Live region.
 * @param length Requested size in bytes.
 * @return Zero or a negative allocation error with the old contents intact.
 */
int Resize(const void* object, size_t length) noexcept {
    auto& region = Object(object);
    if (length == region.length_) {
        return 0;
    }

    const size_t before = (region.length_ + kBytes - 1) / kBytes;
    const size_t after  = (length + kBytes - 1) / kBytes;
    /*
     * Finish outstanding user accesses before changing the backing list.
     * No unpublished resources exist if a remote fault terminates the group.
     */
    auto*  active = region.views_ ? &QuiesceForegroundMemory() : nullptr;
    auto** link   = &region.pages_;
    for (size_t i = 0; i < before && i < after; ++i) {
        link = &(*link)->next_;
    }
    if (after > before) {
        ForegroundSharedPage* added = nullptr;
        for (size_t i = before; i < after; ++i) {
            auto* page = CreateSharedPage();
            if (!page) {
                DropPages(added);
                return -kNoMemory;
            }
            page->next_ = added;
            added       = page;
        }
        if (active && !PrepareGrowth(region, length)) {
            DropPages(added);
            return -kNoMemory;
        }
        *link = added;
    }
    if (active && before != after) {
        RefreshViews(region, length, *active);
    }
    if (after < before) {
        DropPages(*link);
        *link = nullptr;
    }

    /*
     * A prior mapping could have written past a non-aligned end. Never expose
     * those bytes when the object grows, even if it reuses the same last page.
     */
    const size_t boundary = length < region.length_ ? length : region.length_;
    if (boundary % kBytes) {
        auto* page = FindPage(region, boundary);
        __builtin_memset(
            reinterpret_cast<void*>(page->frame_ + boundary % kBytes),
            0,
            kBytes - boundary % kBytes);
    }
    region.length_ = length;
    return 0;
}

/**
 * @brief Copies one segment even when the caller mapped the same physical page.
 * @param destination Writable supervisor alias.
 * @param source Readable supervisor alias.
 * @param count Number of bytes in both verified spans.
 */
void CopyBytes(void* destination, const void* source, size_t count) noexcept {
    auto* output = static_cast<unsigned char*>(destination);
    auto* input  = static_cast<const unsigned char*>(source);
    if (reinterpret_cast<uintptr_t>(output) - reinterpret_cast<uintptr_t>(input) < count) {
        while (count) {
            --count;
            output[count] = input[count];
        }
    } else {
        for (size_t i = 0; i < count; ++i) {
            output[i] = input[i];
        }
    }
}

/**
 * @brief Writes a verified segment, extending the object before publication.
 * @param object Live region.
 * @param offset Byte position in the object.
 * @param source Checked supervisor alias.
 * @param count Size of the source segment.
 * @return Transferred bytes or a negative error.
 */
intptr_t Write(const void* object, size_t offset, const void* source, size_t count) noexcept {
    auto& region = Object(object);
    if (offset > INTPTR_MAX || count > INTPTR_MAX - offset) {
        return -kFileTooLarge;
    }
    if (offset + count > region.length_) {
        if (const int error = Resize(object, offset + count)) {
            return error;
        }
    }

    auto*  page = FindPage(region, offset);
    size_t done = 0;
    while (done < count) {
        const size_t start = (offset + done) % kBytes;
        const size_t chunk = count - done < kBytes - start ? count - done : kBytes - start;
        CopyBytes(
            reinterpret_cast<void*>(page->frame_ + start),
            static_cast<const unsigned char*>(source) + done,
            chunk);
        done += chunk;
        page = page->next_;
    }
    return done;
}

#endif

}  // namespace

/**
 * @brief Acquires page metadata and a cleared frame before publishing the first reference.
 * @return Owned page or null when the pool, frame allocator or identity space is exhausted.
 */
ForegroundSharedPage* CreateSharedPage() noexcept {
    auto* page = g_nextPage ? g_pages.Create() : nullptr;
    if (!page) {
        return nullptr;
    }
    page->frame_ = ClaimKernelFrame();
    if (!page->frame_) {
        g_pages.Destroy(*page);
        return nullptr;
    }

    page->identity_   = g_nextPage++;
    page->references_ = 1;
    __builtin_memset(reinterpret_cast<void*>(page->frame_), 0, kBytes);
    return page;
}

/**
 * @brief Reclaims both resources once all names, descriptions and images let go.
 * @param page Live page for which the caller is surrendering one reference.
 */
void ReleaseSharedPage(ForegroundSharedPage& page) noexcept {
    if (!--page.references_) {
        ReleaseKernelFrame(page.frame_);
        g_pages.Destroy(page);
    }
}

#if MINIOS_MODULE_named_memory
/**
 * @brief Serializes name lookup, exclusive creation, truncation and unlink in the trap owner.
 * @param name Validated slash-prefixed name of at most 63 bytes.
 * @param flags Access and creation flags, ignored for unlink.
 * @param mode Initial permission bits for a newly published object.
 * @param node Storage of an already reserved descriptor, or null for unlink.
 * @return Zero or a negative error without a partially installed name.
 */
int AccessForegroundMemory(
    const char* name,
    unsigned    flags,
    unsigned    mode,
    VfsNode*    node) noexcept {
    constexpr unsigned allowed = kAccessMask | kCreate | kExclusive | kTruncate | kOpenCloseOnExec;
    const unsigned     access  = flags & kAccessMask;
    if (node && ((flags & ~allowed) || (access != kReadWrite && access != kReadOnly) ||
                 (access == kReadOnly && (flags & kTruncate)))) {
        return -kInvalid;
    }

    auto** link = &g_names;
    while (*link && !MatchesText((*link)->name_, name)) {
        link = &(*link)->next_;
    }
    Region* region = *link;
    if (!node) {
        if (!region) {
            return -kNoEntry;
        }
        *link            = region->next_;
        region->name_[0] = 0;
        Collect(*region);
        return 0;
    }
    if (!region) {
        if (!(flags & kCreate)) {
            return -kNoEntry;
        }
        region = g_regions.Create();
        if (!region) {
            return -kNoMemory;
        }
        region->inode_ = g_nextInode++;
        region->mode_  = S_IFREG | (mode & 0777);
        CopyText(region->name_, name);
        *link = region;
    } else if ((flags & kCreate) && (flags & kExclusive)) {
        return -kExists;
    } else if (flags & kTruncate) {
        Resize(region, 0);
    }

    ++region->opens_;
    *node = {
        region,
        Length,
        nullptr,
        Write,
        Close,
        Resize,
        region->inode_,
        0x103,
        region->mode_,
        region->name_};
    return 0;
}

/**
 * @brief Distinguishes page-backed descriptions from contiguous file backends.
 * @param node Open file description under the scheduler gate.
 * @return True when its backend is a shared region.
 */
bool IsForegroundMemory(const VfsNode& node) noexcept {
    return node.size_ == Length;
}

/**
 * @brief Reserves a named page or an inaccessible slot beyond the current end.
 * @param image Destination window, inaccessible to other processors during setup.
 * @param index Free slot in the window.
 * @param node Open shared object.
 * @param offset Aligned byte offset within or beyond the backing store.
 * @param shared True for a shared alias, false for a private snapshot.
 * @return False on allocation failure without retaining any resources.
 */
bool MapForegroundMemory(
    ForegroundImage& image,
    unsigned         index,
    const VfsNode&   node,
    size_t           offset,
    bool             shared) noexcept {
    return BindView(image, index, Object(node.object_), offset, shared, 0);
}

/**
 * @brief Inherits a named page and its reservation without copying shared data.
 * @param image Child window under construction.
 * @param source Live parent view, possibly without a resident frame.
 * @return False if the child reservation could not be created.
 */
bool CloneForegroundMemory(ForegroundImage& image, const ForegroundMemoryView& source) noexcept {
    return BindView(
        image,
        source.index_,
        Object(source.object_),
        source.offset_,
        source.shared_,
        source.image_->frames_[source.index_]);
}

/**
 * @brief Drops a reservation before its image releases the last local frame reference.
 * @param view Reservation being unmapped.
 */
void UnlinkForegroundView(ForegroundMemoryView& view) noexcept {
    auto& region = Object(view.object_);
    *view.link_  = view.next_;
    if (view.next_) {
        view.next_->link_ = view.link_;
    }
    view.image_->views_[view.index_] = nullptr;
    g_views.Destroy(view);
    Collect(region);
}

/**
 * @brief Copies a read across potentially noncontiguous backing frames.
 * @param node Open shared region retained throughout the copy.
 * @param offset Byte position validated by the foreground transfer path.
 * @param destination Supervisor alias valid for the requested byte count.
 * @param count Number of bytes bounded by the remaining extent.
 */
void ReadForegroundMemory(
    const VfsNode& node,
    size_t         offset,
    void*          destination,
    size_t         count) noexcept {
    auto*  page = FindPage(Object(node.object_), offset);
    size_t done = 0;
    while (done < count) {
        const size_t start = (offset + done) % kBytes;
        const size_t chunk = count - done < kBytes - start ? count - done : kBytes - start;
        CopyBytes(
            static_cast<unsigned char*>(destination) + done,
            reinterpret_cast<const void*>(page->frame_ + start),
            chunk);
        done += chunk;
        page = page->next_;
    }
}

#endif

}  // namespace XOS::MiniOS::Detail

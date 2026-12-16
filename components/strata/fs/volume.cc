/**
 * @file volume.cc
 * @brief Public POSIX-style calls and version management.
 */

#include "volume.h"

#include "arena.h"
#include "cipher.h"
#include "container.h"
#include "engine.h"
#include "history.h"
#include "links.h"
#include "index.h"
#include "io.h"
#include "pages.h"
#include "workspace-catalog.h"
#include "../platform/storage.h"

#ifdef STRATA_MIMALLOC
#include "../../../common/mimalloc/allocator.h"
#endif

#include <algorithm>
#include <new>
#include <cstdio>
#include <fcntl.h>

namespace XOS::Strata {

using namespace Detail;

/**
 * @brief Create an unattached volume with optional shared key storage.
 * @param keys Secret provider borrowed until destruction, or null to disable protected files.
 */
Volume::Volume(KeyStore* keys) : engine_(nullptr) {
#ifdef STRATA_MIMALLOC
    auto storage = Common::Mimalloc::AllocateAligned(sizeof(Engine), alignof(Engine));
    if (storage) {
        engine_ = new (storage) Engine();
    }
#else
    engine_ = new (std::nothrow) Engine();
#endif
    if (engine_) {
        engine_->keys_ = keys;
    }
}

/**
 * @brief Release the exclusive connection after all users finish.
 */
Volume::~Volume() {
    auto* parent = engine_ ? engine_->parent_ : nullptr;
    if (parent) {
        std::lock_guard lock(engine_->ownership_);
        if (--engine_->owners_) {
            return;
        }
    }
    if (engine_) {
        std::lock_guard lock(engine_->mutex_);

        /*
         * Destructors cannot report deferred I/O errors. Callers needing confirmation
         * must check Flush or Fsync while the volume is still usable.
         */
        if (engine_->db_.IsOpen() && (engine_->buffered_.pending_ || engine_->buffered_.metadata_ ||
                                      engine_->db_.PendingWal())) {
            (void)Flush();
        }
    }

    /*
     * A final shrink may start the collector for the first time. Join it after
     * writeback and before releasing the database or any of its buffers.
     */
    if (parent) {
        if (GetExitState() == ExitState::CLOSING) {
            (void)WaitForShutdown();
        } else if (
            GetExitState() == ExitState::RUNNING &&
            engine_->requested_gc_.load(std::memory_order_acquire)) {
            (void)WaitForMaintenance();
        }
    }
    if (engine_ && (parent || engine_->buffered_.started_)) {
        engine_->StopWriter();
    }
    if (parent) {
        engine_->db_.Close();
        parent->Release(0);
    }
#ifdef STRATA_MIMALLOC
    if (engine_) {
        engine_->~Engine();
        Common::Mimalloc::Deallocate(engine_);
    }
#else
    delete engine_;
#endif
}

/**
 * @brief Create or exclusively reopen a Strata container and recover its metadata journal.
 * @param file Host path to the single volume container.
 * @param options Creation geometry and per-open settings including workspace durability.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Attach(const std::filesystem::path& file, const Options& options) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run(
        [&] {
            engine_->Init(file, options);

            return 0;
        },
        false);
}

/**
 * @brief Copy the effective geometry and runtime limits.
 * @param options Receives the persisted geometry and effective limits.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Settings(Options& options) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->ViewCall(
        [&] {
            options = engine_->options_;
            return 0;
        },
        true);
}

/**
 * @brief Report the current content ceiling independently from the configured policy.
 * @param bytes Receives the maximum available to this workspace before competing grants.
 * @return Zero on success, or minus one with errno.
 */
int Volume::CacheBudget(std::int64_t& bytes) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->ViewCall(
        [&] {
            bytes = engine_->group_ ? Options::CacheCeiling(
                                          engine_->options_.cache_bytes_, engine_->group_->Budget())
                                    : engine_->cache_budget_;
            return 0;
        },
        true);
}

/**
 * @brief Persist the workspace snapshot limit and expire excess views atomically.
 * @param limit Maximum snapshots in addition to the live workspace.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::SetRetention(std::int64_t limit) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run([&] {
        engine_->Retain(limit);

        return 0;
    });
}

/**
 * @brief Inspect pending write budget usage without triggering a commit.
 * @param bytes Receives unsubmitted bytes including sparse write descriptors.
 * @details A privately staged prefix is excluded. Use Flush to confirm durability.
 * @return Zero on success or minus one with errno for a background failure.
 */
int Volume::PendingBytes(std::int64_t& bytes) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    std::lock_guard lock(engine_->mutex_);
    const auto&     run = engine_->buffered_;
    bytes               = run.bytes_;
    if (run.error_ || !engine_->db_.IsOpen()) {
        errno = run.error_ ? run.error_ : EBADF;
        return -1;
    }
    return 0;
}

/**
 * @brief Commit deferred writes with the session's configured journaling and sync policy.
 * @return Zero on success, or minus one with errno set. Retry after resolving ENOSPC.
 */
int Volume::Flush() {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->ViewCall([&] {
        if (engine_->batch_) {
            return engine_->db_.Fail(EBUSY);
        }
        engine_->FlushMetadata();
        engine_->SealWal();
        return 0;
    });
}

/**
 * @brief Open a file or directory, optionally creating or truncating a file.
 * @param path Absolute path within the volume.
 * @param flags POSIX access mode and optional creation or append flags.
 * @param mode Requested Unix permissions in the low nine bits.
 * @return Private descriptor on success, or -1 with errno set.
 */
int Volume::Open(const std::string& path, int flags, int mode) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;

    return engine.Run(
        [&] {
            /*
             * Opening another ordinary file does not consume a pending data
             * group. Finish a private stream before starting a namespace write.
             */
            if ((flags & O_CREAT) && engine.buffered_.prepared_) {
                engine.Drain();
                if (engine.db_.error_) {
                    return -1;
                }
            }
            auto    name = Clean(engine_->db_, path);
            Version info;
#ifndef STRATA_NO_CACHE
            PageLocation alias;
            if ((flags & (O_CREAT | O_TRUNC)) || !engine.buffered_.names_.empty() ||
                !engine.open_index_.Lookup(engine, name, info, alias))
#endif
            {
                info = Detail::Find(engine, name);
            }
            if ((flags & 3) == 3) {
                return engine_->db_.Fail(EINVAL);
            }

            if (info.mode_) {
                if ((flags & O_EXCL) && (flags & O_CREAT)) {
                    return engine_->db_.Fail(EEXIST);
                }
                if (IsDirectory(info) && (flags & (3 | O_TRUNC | O_CREAT))) {
                    return engine_->db_.Fail(EISDIR);
                }

#ifdef O_DIRECTORY
                if ((flags & O_DIRECTORY) && !IsDirectory(info)) {
                    return engine_->db_.Fail(ENOTDIR);
                }
#endif
            } else {
                if (!(flags & O_CREAT)) {
                    return engine_->db_.Fail(ENOENT);
                }

#ifdef O_DIRECTORY
                if (flags & O_DIRECTORY) {
                    return engine_->db_.Fail(ENOTDIR);
                }
#endif

                Detail::Directory(engine, Parent(name));
            }

            /*
             * Close lowers the candidate when it frees an earlier slot. A
             * contiguous sequence of opens never rescans the occupied prefix.
             */
            int fd = engine.next_descriptor_;
            while (engine.handles_.Find(fd)) {
                if (fd == INT32_MAX) {
                    return engine_->db_.Fail(EMFILE);
                }
                ++fd;
            }

            if (engine.db_.error_) {
                return -1;
            }

            {
                if (!info.mode_) {
                    const int bits = kRegular | (mode & 0777);
                    if (Synchronous(flags) || !engine.StageName({}, name, bits)) {
                        engine.NamespaceChange(
                            [&] {
                                Detail::Publish(engine, name, {0, 0, bits});
                                Detail::Touch(engine, name);
                            },
                            Synchronous(flags));
                    }
                } else if (flags & O_TRUNC) {
                    if (!(flags & 3)) {
                        return engine_->db_.Fail(EINVAL);
                    }
                    Detail::Resize(engine, name, 0, !Synchronous(flags));
                }
            }
            if (engine.db_.error_) {
                return -1;
            }
            Handle description{std::move(name), flags};
#ifndef STRATA_NO_CACHE
            const auto epoch = engine.PageEpoch();
            if (alias.version_) {
                description.location_ = alias;
            } else if (
                engine.options_.cache_bytes_ && !(epoch & 1) && !(flags & O_TRUNC) &&
                info.version_ && info.size_ >= 1024 && info.size_ <= 16384 && info.key_.empty() &&
                !IsDirectory(info) && description.path_.starts_with('/')) {
                description.location_.Capture(info, epoch);
            }
#endif
            engine.handles_.Insert(fd, std::move(description));
#ifndef STRATA_NO_CACHE
            engine.open_index_.Add(engine, fd);
#endif
            engine.next_descriptor_ = fd == INT32_MAX ? fd : fd + 1;

            return fd;
        },
        true,
        !(flags & O_TRUNC) && !Synchronous(flags),
        false,
        true);
}

/**
 * @brief Release one descriptor and collect a detached object on its last close.
 * @param fd Open private descriptor owned by this volume.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Close(int fd) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;

    return engine.Run(
        [&] {
            auto* handle = Detail::Lookup(engine, fd);
            if (!handle) {
                return -1;
            }
            const auto& name    = handle->path_;
            auto*       pending = engine.buffered_.Find(name);
            if ((pending && (pending->Owns(fd) || !pending->fd_)) || name.starts_with('@')) {
                engine.Drain(pending);
                if (engine.db_.error_) {
                    return -1;
                }
            }
            if (name.starts_with('@')) {
                bool last = true;
                for (const auto key : engine.handles_.Active()) {
                    if (key != fd && engine.handles_.Find(key)->path_ == name) {
                        last = false;
                        break;
                    }
                }
                if (last) {
                    engine.Change([&] { RemoveVersions(engine, name); });
                    if (engine.db_.error_) {
                        return -1;
                    }
                }
            }
#ifndef STRATA_NO_CACHE
            engine.open_index_.Remove(engine, *handle);
#endif
            engine.handles_.Erase(fd);
            engine.next_descriptor_ = std::min(fd, engine.next_descriptor_);
            return 0;
        },
        true,
        true,
        false,
        true);
}

/**
 * @brief Read from the cursor and advance it by the number of returned bytes.
 * @param fd Open private descriptor owned by this volume.
 * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
 * @param count Requested byte count.
 * @return Bytes read, zero at EOF, or -1 with errno set.
 */
std::int64_t Volume::Read(int fd, void* buffer, std::size_t count) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run(
        [&] { return engine_->ReadCurrent(fd, buffer, count, 0, false); }, true, true);
}

/**
 * @brief Publish one file revision and advance the cursor, honoring append mode.
 * @param fd Open private descriptor owned by this volume.
 * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
 * @param count Requested byte count.
 * @return Bytes written or -1 with errno set.
 */
std::int64_t Volume::Write(int fd, const void* buffer, std::size_t count) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.Run(
        [&]() -> Number {
            if (!engine.options_.writeback_bytes_ || engine.batch_ || engine.options_.log_wal_) {
                return Detail::Transfer(engine, fd, nullptr, buffer, count, 0, true, false);
            }

            /*
             * Resolve append against the latest buffered EOF even through a different handle.
             */
            auto* handle = Lookup(engine, fd);
            if (!handle) {
                return -1;
            }
            auto offset = handle->offset_;
            if (handle->flags_ & O_APPEND) {
                const auto* current = engine.buffered_.Find(handle->path_, &handle->slot_);
                offset              = current ? current->size_ : Get(engine, handle->path_).size_;
                if (engine.db_.error_) {
                    return -1;
                }
            }
            auto written = engine.Stage(fd, buffer, count, offset);
            if (written > 0) {
                handle->offset_ = offset + written;
            }
            return written;
        },
        true,
        true);
}

/**
 * @brief Read from a byte offset without changing the descriptor cursor.
 * @param fd Open private descriptor owned by this volume.
 * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
 * @param count Requested byte count.
 * @param offset Nonnegative stream offset in bytes.
 * @return Bytes read, zero at EOF, or -1 with errno set.
 */
std::int64_t Volume::Pread(int fd, void* buffer, std::size_t count, std::int64_t offset) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run(
        [&] { return engine_->ReadCurrent(fd, buffer, count, offset, true); }, true, true);
}

/**
 * @brief Publish a positioned write without changing the cursor, even under O_APPEND.
 * @details Workspace overwrites may be deferred. Check Flush or Fsync for durability.
 * @param fd Open private descriptor owned by this volume.
 * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
 * @param count Requested byte count.
 * @param offset Nonnegative stream offset in bytes.
 * @return Bytes written or -1 with errno set.
 */
std::int64_t Volume::Pwrite(int fd, const void* buffer, std::size_t count, std::int64_t offset) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run([&] { return engine_->Stage(fd, buffer, count, offset); }, true, true);
}

/**
 * @brief Set the descriptor cursor without allocating storage for holes.
 * @param fd Open private descriptor owned by this volume.
 * @param offset Signed displacement in bytes relative to origin.
 * @param origin SEEK_SET, SEEK_CUR or SEEK_END.
 * @return New byte position or -1 with errno set.
 */
std::int64_t Volume::Lseek(int fd, std::int64_t offset, int origin) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run(
        [&]() -> Number {
            /*
             * Resolve the descriptor before inspecting its cursor or access mode.
             */
            auto* description = Detail::Lookup(*engine_, fd);
            if (!description) {
                return -1;
            }
            auto& handle = *description;
            if (origin != SEEK_SET && origin != SEEK_CUR && origin != SEEK_END) {
                return engine_->db_.Fail(EINVAL);
            }

            /*
             * Resolve the origin first so the signed displacement can be checked before addition.
             */
            const auto* run =
                origin == SEEK_END ? engine_->buffered_.Find(handle.path_, &handle.slot_) : nullptr;
            Number base = origin == SEEK_SET   ? 0
                          : origin == SEEK_CUR ? handle.offset_
                          : run                ? run->size_
                                               : Detail::Get(*engine_, handle.path_).size_;
            if (offset < -base || offset > kMax - base) {
                return engine_->db_.Fail(EINVAL);
            }

            return handle.offset_ = base + offset;
        },
        true,
        true);
}

/**
 * @brief Commit pending overwrites and request a full host sync of the container.
 * @param fd Open private descriptor owned by this volume.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Fsync(int fd) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run(
        [&] {
            if (engine_->batch_) {
                return engine_->db_.Fail(EBUSY);
            }
            if (!Detail::Lookup(*engine_, fd)) {
                return -1;
            }
            engine_->Synchronize();
            return 0;
        },
        true,
        true);
}

/**
 * @brief Resize the writable object identified by a descriptor.
 * @param fd Open private descriptor owned by this volume.
 * @param size New logical byte length.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Ftruncate(int fd, std::int64_t size) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run(
        [&] {
            /*
             * Resolve the descriptor before inspecting its cursor or access mode.
             */
            auto* description = Detail::Lookup(*engine_, fd);
            if (!description) {
                return -1;
            }
            auto& handle = *description;
            if (!(handle.flags_ & 3)) {
                return engine_->db_.Fail(EBADF);
            }
            engine_->StageResize(fd, handle.path_, size, Synchronous(handle.flags_));
            return 0;
        },
        true,
        true);
}

/**
 * @brief Resize a regular file and zero-fill any logical extension.
 * @param path Absolute path within the volume.
 * @param size New logical byte length.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Truncate(const std::string& path, std::int64_t size) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run(
        [&] {
            engine_->StageResize(0, Clean(engine_->db_, path), size, false);
            return 0;
        },
        true,
        true);
}

/**
 * @brief Create one directory under an existing parent.
 * @param path Absolute path within the volume.
 * @param mode Requested Unix permissions in the low nine bits.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Mkdir(const std::string& path, int mode) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;

    return engine.Run([&] {
        auto name = Clean(engine_->db_, path);
        if (Detail::Find(engine, name).mode_) {
            return engine_->db_.Fail(EEXIST);
        }
        Detail::Directory(engine, Parent(name));
        engine.NamespaceChange([&] {
            /*
             * The birth revision survives directory moves and descendant edits.
             * Legacy directories keep their zero identity until recreated.
             */
            Detail::Publish(engine, name, {0, 0, kDirectory | (mode & 0777), 0, 0, engine.seq_});
            Detail::Touch(engine, name);
        });

        return 0;
    });
}

/**
 * @brief Publish a deletion while retaining live descriptors and historical versions.
 * @param path Absolute path within the volume.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Unlink(const std::string& path) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run(
        [&] {
            auto name = Clean(engine_->db_, path);
            auto info = Detail::Get(*engine_, name);
            if (IsDirectory(info)) {
                return engine_->db_.Fail(EISDIR);
            }
            if (engine_->handles_.Active().empty()) {
                if (!info.size_ && info.key_.empty() && engine_->StageName(name, {}, 0)) {
                    return 0;
                }
                engine_->NamespaceChange(
                    [&] {
                        Publish(*engine_, name, {});
                        Touch(*engine_, name);
                    },
                    info.size_ != 0 && !engine_->options_.log_wal_);
            } else {
                Detail::Replace(*engine_, name, {});
            }
            return 0;
        },
        true,
        false,
        false,
        true);
}

/**
 * @brief Remove an empty non-root directory.
 * @param path Absolute path within the volume.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Rmdir(const std::string& path) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run([&] {
        auto name = Clean(engine_->db_, path);
        if (name == "/") {
            return engine_->db_.Fail(EBUSY);
        }
        Detail::Directory(*engine_, name);
        Data prefix(Table::CHILD, name);
        Row  child;
        if (engine_->db_.Read(prefix, child, 1) && child.Key().starts_with(View(prefix))) {
            return engine_->db_.Fail(ENOTEMPTY);
        }
        if (engine_->handles_.Active().empty()) {
            engine_->NamespaceChange([&] {
                Publish(*engine_, name, {});
                Touch(*engine_, name);
            });
        } else {
            Detail::Replace(*engine_, name, {});
        }
        return 0;
    });
}

/**
 * @brief Move a file or subtree atomically and preserve open descriptions.
 * @param path Absolute path within the volume.
 * @param destination Absolute replacement path.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Rename(const std::string& path, const std::string& destination) {
    return MoveEntry(path, destination, true);
}

/**
 * @brief Rename within a workspace without replacing another entry.
 * @param path Absolute source path.
 * @param destination Absolute destination path.
 * @return Zero on success or -1 with EEXIST for an occupied target or another errno on failure.
 */
int Volume::RenameExclusive(const std::string& path, const std::string& destination) {
    return MoveEntry(path, destination, false);
}

/**
 * @brief Resolve and move both paths under the same volume lock.
 * @param path Absolute source path.
 * @param destination Absolute destination path.
 * @param replace Allow replacing an existing destination.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::MoveEntry(const std::string& path, const std::string& destination, bool replace) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;

    return engine.Run(
        [&] {
            auto name   = Clean(engine_->db_, path);
            auto target = Clean(engine_->db_, destination);
            auto info   = Detail::Get(engine, name);
            if (name == target) {
                return 0;
            }

            if (name == "/" || target == "/") {
                return engine_->db_.Fail(EBUSY);
            }
            if (target.starts_with(name + "/")) {
                return engine_->db_.Fail(EINVAL);
            }
            Detail::Directory(engine, Parent(target));

            /*
             * Replacing a directory is valid only for an empty destination of the same type.
             */
            auto existing = Detail::Find(engine, target);
            if (existing.mode_) {
                if (!replace) {
                    return engine_->db_.Fail(EEXIST);
                }
                if (IsDirectory(info) != IsDirectory(existing)) {
                    return engine_->db_.Fail(IsDirectory(info) ? ENOTDIR : EISDIR);
                }
                if (IsDirectory(existing)) {
                    engine.ApplyNames();
                    if (Detail::Tree(engine, target).size() != 1) {
                        return engine_->db_.Fail(ENOTEMPTY);
                    }
                }
            }

            /*
             * A closed regular file with a vacant destination has no subtree or
             * detached handles. Publish both names without copying the handle map.
             */
            if (!IsDirectory(info) && !existing.mode_ && engine.handles_.Active().empty()) {
                if (!info.size_ && info.key_.empty() && engine.StageName(name, target, 0)) {
                    return 0;
                }
                engine.NamespaceChange([&] {
                    info.source_ = info.version_;
                    Publish(engine, target, info, name);
                    Publish(engine, name, {});
                    Touch(engine, target);
                    if (Parent(target) != Parent(name)) {
                        Touch(engine, name);
                    }
                });
            } else {
                Detail::Replace(engine, name, target);
            }
            return 0;
        },
        true,
        false,
        false,
        true);
}

/**
 * @brief Read current metadata for a live path.
 * @param path Absolute path within the volume.
 * @param info Receives a copy of the selected file metadata.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Stat(const std::string& path, Version& info) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
#ifndef STRATA_NO_CACHE
    /*
     * Two matching even observations ensure the hit did not overlap a mutation.
     */
    auto before = engine_->epoch_.load();
    if (!(before & 1) && GetExitState() != ExitState::CLOSING &&
        !engine_->selected_.load(std::memory_order_acquire) && !engine_->buffered_.pending_ &&
        engine_->heads_.Get(path, info) && engine_->epoch_.load() == before) {
        if (!info.mode_) {
            errno = ENOENT;
            return -1;
        }
        return 0;
    }
#endif
    return engine_->ViewCall([&] {
        auto name     = Clean(engine_->db_, path);
        auto boundary = engine_->Boundary();
        info          = Detail::Get(*engine_, name, boundary);
        if (boundary != kMax && info.mode_) {
            auto previous = Detail::Find(*engine_, name);
            if (previous.version_ > boundary) {
                info.source_ = info.version_;
                info.parent_ = previous.version_;
            }
        }
        return 0;
    });
}

/**
 * @brief Read metadata for an open file, including an unlinked object.
 * @param fd Open private descriptor owned by this volume.
 * @param info Receives a copy of the selected file metadata.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Fstat(int fd, Version& info) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run([&] {
        auto* handle = Detail::Lookup(*engine_, fd);
        if (!handle) {
            return -1;
        }
        info = Detail::Get(*engine_, handle->path_);
        return 0;
    });
}

/**
 * @brief List immediate child names in bytewise order without dot entries.
 * @param path Absolute path within the volume.
 * @param names Receives direct child basenames.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Readdir(const std::string& path, std::vector<std::string>& names) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->ViewCall([&] {
        /*
         * A listing of a detached checkout must not publish file revisions
         * or rebuild the writable index. Keep selection and scan serialized.
         */
        const auto boundary = engine_->Boundary();
        if (boundary != kMax) {
            return ReaddirVersion(path, boundary, names);
        }
        auto name = Clean(engine_->db_, path);
        Detail::Directory(*engine_, name);
        names.clear();

        /*
         * Copy selected records before the cached query is returned to its owner.
         */
        Data prefix(Table::CHILD, name);
        engine_->db_.Scan(prefix, [&](const Row& row) {
            auto key = row.Key().substr(View(prefix).size());
            if (key.empty()) {
                engine_->db_.Fail(EIO);
                return false;
            }
            names.emplace_back(key.substr(0, key.size() - 1));
            return true;
        });

        return 0;
    });
}

/**
 * @brief Enumerate allocated segment numbers and their last modification revisions.
 * @param path Absolute path within the volume.
 * @param version Workspace snapshot identifier or exact legacy revision.
 * @param blocks Receives allocated segments ordered by index.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Blocks(const std::string& path, std::int64_t version, std::vector<Block>& blocks)
    const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
#ifdef STRATA_NO_HISTORY
    return engine_->ViewCall([&] { return engine_->db_.Fail(ENOTSUP); });
#endif

    return engine_->ViewCall([&] {
        auto name = Clean(engine_->db_, path);
        auto info = SnapshotEntry(*engine_, name, version);
        if (IsDirectory(info)) {
            return engine_->db_.Fail(EISDIR);
        }

        /*
         * Copy selected records before the cached query is returned to its owner.
         */
        blocks.clear();
        engine_->db_.Scan(Data(Table::LINK, name, info.version_), [&](const Row& row) {
            Row segment;
            if (!engine_->db_.Need(Data(Table::SEGMENT, row.Int()), segment, 16)) {
                return false;
            }
            blocks.push_back({Field(row.Key(), row.Key().size() - 8), segment.Int(1), version});
            return true;
        });

        return 0;
    });
}

/**
 * @brief Find current basenames matching a substring under a directory with ASCII case folding.
 * @param path Absolute path within the volume.
 * @param term UTF-8 basename fragment, empty to match all names.
 * @param matches Receives matching absolute paths in bytewise order.
 * @param limit Maximum result count, zero for an empty result.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Search(
    const std::string&        path,
    const std::string&        term,
    std::vector<std::string>& matches,
    std::size_t               limit) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run([&] {
        Detail::Search(*engine_, Clean(engine_->db_, path), term, matches, limit);
        return 0;
    });
}

/**
 * @brief Read a complete regular file into caller-owned memory.
 * @param path Absolute path within the volume.
 * @param data Receives an owned copy of the file bytes.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::ReadFile(const std::string& path, std::vector<unsigned char>& data) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;

    return engine.ViewCall(
        [&] {
            if (!path.starts_with('/')) {
                return engine.db_.Fail(EINVAL);
            }

            const auto boundary = engine.Boundary();
            if (auto it = engine.cache_.find(path);
                boundary == kMax && it != engine.cache_.end() && !engine.buffered_.Find(path)) {
                data = it->second;
                return 0;
            }
            auto name = Clean(engine_->db_, path);
            auto info = Detail::Get(engine, name, boundary);
            if (IsDirectory(info)) {
                return engine_->db_.Fail(EISDIR);
            }
            if (engine.db_.error_) {
                return -1;
            }
            auto*       pending = boundary == kMax ? engine.buffered_.Find(name) : nullptr;
            const auto& window  = engine.buffered_.files_.front();
            if (pending && !pending->image_.empty()) {
                data.resize(pending->size_);
                return engine.ReadImage(*pending, data.data(), data.size(), 0);
            }
            if (boundary == kMax && !engine.buffered_.pending_ && window.Split() &&
                window.version_ == info.version_ && window.path_ == name) {
                data.resize(info.size_);
                window.CopyOut(data.data(), data.size(), 0);
                return 0;
            }
            const auto length = pending ? pending->size_ : info.size_;
            if (static_cast<std::uint64_t>(length) > data.max_size()) {
                return engine.db_.Fail(EFBIG);
            }
            if (pending && pending->shrinking_) {
                if (auto it = engine.cache_.find(name); it != engine.cache_.end()) {
                    data.assign(it->second.begin(), it->second.begin() + length);
                    return 0;
                }
            }
            data.assign(length, 0);
            const auto valid = std::min(info.size_, length);
            for (Number i = 0; i < valid;) {
                /*
                 * Leave unmapped suffixes zeroed and copy only bytes within the logical EOF.
                 */
                auto bytes = Detail::Load(
                    engine, name, info.version_, i / engine.options_.page_size_, info.key_);
                if (engine.db_.error_) {
                    return -1;
                }
                std::copy_n(
                    bytes.begin(),
                    std::min<std::size_t>(bytes.size(), valid - i),
                    data.begin() + i);
                i += std::min(valid - i, engine.options_.page_size_);
            }
            if (pending) {
                if (!pending->shrinking_) {
                    engine.Overlay(*pending, data.data(), data.size(), 0);
                }
                return 0;
            }

            const auto room =
                engine.CacheLimit(engine.cached_ + engine.buffered_.images_ + info.size_) -
                engine.buffered_.images_;
            if (boundary == kMax && info.key_.empty() && info.size_ && info.size_ <= room &&
                !engine.encoded_.contains(name)) {
                if (engine.cached_ > room - info.size_) {
                    engine.ClearImages();
                }

                if (engine.cache_.emplace(name, data).second) {
                    engine.cached_ += info.size_;
#ifndef STRATA_NO_CACHE
                    engine.read_cache_.Trim((room - engine.cached_) / engine.options_.page_size_);
#endif
                }
            }

            return 0;
        },
        true);
}

/**
 * @brief Apply positional edits to a single private revision before publishing the head.
 * @param fd Live writable private descriptor.
 * @param context Borrowed synchronous callback context.
 * @param action Return zero to publish or nonzero to cancel.
 * @return Zero on success or minus one with errno.
 */
int Volume::RunEdit(int fd, const void* context, int (*action)(const void*, FileEdit&)) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }

    /*
     * The descriptor cannot be renamed or closed while the edit borrows its path.
     */
    auto& engine = *engine_;
    return engine.Run([&] {
        auto* handle = Lookup(engine, fd);
        if (!handle || (handle->flags_ & (O_WRONLY | O_RDWR)) == O_RDONLY) {
            return engine.db_.Fail(EBADF);
        }
        const auto& path = handle->path_;
        auto        info = Get(engine, path);
        if (engine.db_.error_ || IsDirectory(info)) {
            return engine.db_.Fail(EISDIR);
        }

        /*
         * Extract the node before Index invalidates the original head. A failed edit
         * discards speculative bytes and subsequent reads use the committed mapping.
         */
        auto   cached = engine.cache_.extract(path);
        Bytes  empty;
        Bytes* image = nullptr;
        if (cached) {
            engine.cached_ -= cached.mapped().size();
            image = &cached.mapped();
            if (static_cast<Number>(image->size()) != info.size_) {
                return engine.db_.Fail(EIO);
            }
        } else if (
            !info.size_ && engine.CacheLimit(1) && info.key_.empty() && path.starts_with('/')) {
            image = &empty;
        }

        engine.buffered_.Evict();
        auto&    scratch = engine.buffered_.files_.front();
        FileEdit edit(
            engine, path, info, (handle->flags_ & (O_WRONLY | O_RDWR)) == O_RDWR, image, scratch);
        engine.Change([&] {
            engine.editing_ = true;
            int result      = action(context, edit);
            if (result) {
                engine.db_.Fail(ECANCELED);
            }

            /*
             * A nonzero source means no byte changed. Keep the existing file revision.
             */
            if (!engine.db_.error_ && !info.version_) {
                edit.Flush();
                if (!engine.db_.error_) {
                    Publish(engine, path, info);
                    Touch(engine, path);
                }
            }
            scratch.ClearEdits();
            engine.editing_ = false;
        });
#ifndef STRATA_NO_CACHE
        if (!engine.db_.error_ && edit.image_ && info.size_) {
            if (engine.cached_ > engine.CacheLimit() - info.size_) {
                engine.ClearImages();
            }
            if (cached) {
                engine.cache_.insert(std::move(cached));
            } else {
                engine.cache_.emplace(path, std::move(empty));
            }
            engine.cached_ += info.size_;
            engine.read_cache_.Trim(
                (engine.CacheLimit() - engine.cached_) / engine.options_.page_size_);
        }
#endif
        return 0;
    });
}

/**
 * @brief Commit several revisions together and restore descriptors on any failed call.
 * @param context Borrowed callable address.
 * @param action Synchronous callback. Return zero to commit. Do not dispatch volume calls to other
 * threads.
 * @return Zero on success, or -1 with errno set.
 * @details A failed nested operation aborts the entire batch even if the callback ignores it.
 */
int Volume::RunBatch(const void* context, int (*action)(const void*, Volume&)) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.Run([&] {
        if (engine.batch_) {
            return engine.db_.Fail(EBUSY);
        }
        if (!engine.Begin()) {
            return -1;
        }

        /*
         * Preserve all cursors until the commit is known to be durable.
         */
        auto       handles        = engine.handles_;
        const auto nextDescriptor = engine.next_descriptor_;
        engine.batch_             = true;
        int result                = action(context, *this);
        engine.batch_             = false;
        if (result) {
            engine.db_.Fail(ECANCELED);
        }
        engine.Finish();
        if (engine.db_.error_) {
            std::swap(engine.handles_, handles);
#ifndef STRATA_NO_CACHE
            engine.open_index_.Rebuild(engine);
#endif
            engine.next_descriptor_ = nextDescriptor;
        }
        return 0;
    });
}

/**
 * @brief Estimate remaining logical capacity without scanning physical extents.
 * @param bytes Remaining logical volume quota capped by the host's free space.
 * @param files Remaining regular file quota.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Capacity(std::int64_t& bytes, std::int64_t& files) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.Run([&] {
        if (Platform::Available(engine.file_, bytes) < 0) {
            return -1;
        }
        bytes = std::min(bytes, engine.options_.max_volume_size_ - engine.bytes_);
        files = engine.options_.max_files_ - engine.files_;
        return 0;
    });
}

/**
 * @brief Measure allocated, reusable and available space under the volume lock.
 * @param space Receives byte counts for the open volume.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Usage(Space& space) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.ViewCall([&] {
        engine.FlushMetadata();
        if (engine.db_.error_) {
            return -1;
        }
        auto& db = engine.db_;
        db.MetadataUsage(space);
        space.volume_ = Backing(db).PhysicalSize();
        if (space.volume_ < 0) {
            return db.Fail(EIO);
        }
        space.reusable_ =
            8192LL * db.FreePages() +
            std::max<Number>(0, space.volume_ - Backing(db).CommittedSize(engine.tail_));
        space.payload_ = space.raw_ = 0;
        space.content_end_          = engine.tail_;
        space.holes_ = space.largest_hole_ = space.fragments_ = 0;
        db.Scan(Data(Table::FREE), [&](const Row& row) {
            space.reusable_ += row.Int();
            space.holes_ += row.Int();
            space.largest_hole_ = std::max(space.largest_hole_, row.Int());
            ++space.fragments_;
            return true;
        });
        db.Scan(Data(Table::PAYLOAD), [&](const Row& row) {
            space.payload_ += row.Int(4);
            space.raw_ += row.Int(2) < 0 ? row.Int(4) : SpanIndex::Length(row.Int(2));
            return true;
        });
        return Platform::Available(engine.file_, space.available_);
    });
}

/**
 * @brief Limit physical file growth for the current session.
 * @param bytes Physical byte ceiling, zero for unlimited growth within the format.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::SetCapacity(std::int64_t bytes) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;

    return engine.ViewCall(
        [&] {
            if (engine.batch_) {
                return engine_->db_.Fail(EBUSY);
            }
            if (bytes < 0) {
                return engine_->db_.Fail(EINVAL);
            }

            /*
             * Reject ceilings below the current length instead of silently discarding live data.
             */
            engine.FlushMetadata();
            if (engine.db_.error_) {
                return -1;
            }
            auto& container = Backing(engine.db_);
            if (bytes && bytes < container.PhysicalSize()) {
                return engine_->db_.Fail(ENOSPC);
            }
            container.limit_ = bytes;
            return 0;
        },
        true);
}

/**
 * @brief Release free metadata pages and trim unused trailing bytes.
 * @param pages Metadata budget in 8 KiB units, zero for a full checkpoint or vacuum.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Reclaim(std::int64_t pages) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.Run([&] {
        auto& db = engine.db_;
        if (engine.batch_ || pages < 0) {
            return db.Fail(engine.batch_ ? EBUSY : EINVAL);
        }
        engine.FlushMetadata();
        if (HasDiscarded(engine)) {
            engine.Change([&] { CollectDiscarded(engine, kMax); });
        }
        return engine.Vacuum(pages);
    });
}

/**
 * @brief Create an empty protected file with a fresh independent external key.
 * @param path Absolute path within the volume.
 * @param mode Requested Unix permissions in the low nine bits.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::CreateProtected(const std::string& path, int mode) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;

    return engine.Run([&] {
        if (engine.batch_) {
            return engine_->db_.Fail(EBUSY);
        }
        if (!engine.keys_) {
            return engine_->db_.Fail(ENOTSUP);
        }
        auto name = Clean(engine_->db_, path);
        Detail::Directory(engine, Parent(name));
        if (Detail::Find(engine, name).mode_) {
            return engine_->db_.Fail(EEXIST);
        }

        /*
         * Create the per-file secret before publishing its public identifier.
         */
        if (engine.db_.error_) {
            return -1;
        }
        auto id = NewSecret(engine.db_, *engine.keys_);
        if (engine.db_.error_) {
            return -1;
        }
        {
            engine.Change([&] {
                Version info{0, 0, kRegular | (mode & 0777)};
                info.key_ = id;
                Detail::Publish(engine, name, info);
                Detail::Touch(engine, name);
            });
        }
        if (engine.db_.error_) {
            (void)engine.keys_->Destroy(id);
        }

        return 0;
    });
}

}

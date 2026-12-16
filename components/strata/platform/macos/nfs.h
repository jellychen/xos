/**
 * @file nfs.h
 * @brief Per-mount state for a local-only NFSv3 endpoint.
 */

#ifndef STRATA_PLATFORM_MACOS_NFS_H
#define STRATA_PLATFORM_MACOS_NFS_H

#include "xdr.h"
#include "../platform.h"
#include "../mount-tree.h"

#include <array>
#include <unordered_map>

namespace XOS::Strata::Platform {

#ifndef STRATA_NO_PERF
/**
 * @brief Optional thread-local counters for a measured mount. Indexed by NFSv3 procedure.
 */
struct NfsMetrics {
    /**
     * @brief Borrowed only on the benchmark's mount thread.
     */
    inline static thread_local NfsMetrics* current_ = nullptr;

    /**
     * @brief Requests, failures and physical synchronization calls per procedure.
     */
    std::array<std::uint64_t, 22> calls_{}, failures_{}, syncs_{};

    /**
     * @brief Elapsed nanoseconds inside physical synchronization calls per procedure.
     */
    std::array<std::uint64_t, 22> sync_ns_{};

    /**
     * @brief WRITE requests grouped by the client's stable_how value.
     */
    std::array<std::uint64_t, 3> writes_{};
};
#endif

/**
 * @brief Serialize MOUNT and NFS requests against one borrowed live volume.
 */
class Nfs {
public:

    /**
     * @brief Initialize a new handle namespace and write verifier.
     * @param volume Attached backend, valid until all requests finish.
     */
    explicit Nfs(MountTree& volume);

    /**
     * @brief Dispatch one bounded RPC record without stream framing.
     * @param input Complete request record.
     * @param reply Output storage that may retain capacity between requests.
     * @return True for a complete reply, false to drop a malformed connection.
     */
    bool Dispatch(std::string_view input, std::string& reply);

    /**
     * @brief Maximum file data bytes in one request. Multiple of the default page size.
     */
    static constexpr std::uint32_t kTransfer = 256 * 1024;

private:

    /**
     * @brief Assign stable handles within this mount, preserving regular file identities.
     * @param path Canonical absolute name.
     * @param info Current live attributes.
     * @return Opaque handle, with one reserved for the root.
     */
    std::uint64_t Remember(const std::string& path, const Version& info);

    /**
     * @brief Verify handle type, existence and current identity.
     * @param id Mount-local identifier.
     * @param path Receives the live name.
     * @param info Receives its attributes.
     * @return Zero or a positive NFS status.
     */
    int Resolve(std::uint64_t id, std::string& path, Version& info);

    /**
     * @brief Encode a paged directory result with optional attributes and handles.
     * @param wire Request cursor and output builder.
     * @param reply Output storage for enforcing the negotiated reply limit.
     * @param path Directory name.
     * @param info Current directory attributes.
     * @param plus Include post-operation attributes and handles.
     * @return Zero or a positive NFS status.
     */
    int
    List(Xdr& wire, std::string& reply, const std::string& path, const Version& info, bool plus);

    /**
     * @brief Dispatch the NFS portion after the RPC header.
     * @param wire Request cursor and output builder.
     * @param reply Output storage for direct read buffers.
     * @param op NFS procedure number.
     * @return Zero or a positive NFS status.
     */
    int Request(Xdr& wire, std::string& reply, std::uint32_t op);

    /**
     * @brief Borrowed backend and immutable per-mount write verifier.
     */
    MountTree&    volume_;
    std::uint64_t verifier_ = 0;

    /**
     * @brief Reverse handles and stable directory IDs, scoped to one local mount.
     */
    std::unordered_map<std::uint64_t, std::string> paths_;
    std::unordered_map<std::string, std::uint64_t> directories_;
    std::uint64_t                                  next_ = 1ULL << 63;

    /**
     * @brief Cache one directory listing until its revision changes.
     */
    std::vector<std::string> names_;
    std::string              listing_;
    std::int64_t             listed_ = 0;
};

/**
 * @brief Serve NFSv3 over a private Unix-domain endpoint until unmount.
 * @param session Registration held by the calling volume.
 * @param volume Attached filesystem kept alive for the mount.
 * @param target Absolute host path of an empty directory.
 * @return Zero after unmount or minus one with errno set.
 */
[[nodiscard]] int MountNfs(Session& session, MountTree& volume, const std::string& target);

}

#endif

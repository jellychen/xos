/**
 * @file macos.cc
 * @brief Exercise the private macOS mount protocol without a privileged mount.
 */

#include "../../components/strata/platform/macos/fskit.h"
#include "../../components/strata/platform/macos/nfs.h"

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <random>
#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Platform::Xdr;

/**
 * @brief Stop on a malformed reply or an unexpected volume state.
 * @param ok Required test invariant.
 * @param line Source line of the failed assertion.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "macOS mount protocol test failed at line %d\n", line);
        std::abort();
    }
}

#define STRATA_EXPECT(expr) Check((expr), __LINE__)

/**
 * @brief Build an authenticated RPC header and optional initial file handle.
 * @param request Reusable outgoing buffer.
 * @param procedure Version three operation number.
 * @param id File handle, or zero for a MOUNT call.
 * @return Cursor positioned at the remaining procedure arguments.
 */
Xdr Request(std::string& request, unsigned procedure, std::uint64_t id) {
    std::string auth;
    Xdr         user({}, auth);
    user.Put(0);
    user.PutBytes("");
    user.Put(geteuid());
    user.Put(getegid());
    user.Put(0);

    request.clear();
    Xdr wire({}, request);
    wire.Put(42);
    wire.Put(0);
    wire.Put(2);
    wire.Put(id ? 100003 : 100005);
    wire.Put(3);
    wire.Put(procedure);
    wire.Put(1);
    wire.PutBytes(auth);
    wire.PutWide(0);
    if (id) {
        wire.Put(8);
        wire.PutWide(id);
    }
    return wire;
}

/**
 * @brief Validate RPC framing and consume the procedure status.
 * @param server In-process dispatcher.
 * @param request Complete RPC call, reused for scratch after dispatch.
 * @param reply Storage valid until the next call.
 * @return Cursor reading the successful result union.
 */
Xdr Call(Platform::Nfs& server, std::string& request, std::string& reply) {
    STRATA_EXPECT(server.Dispatch(request, reply));
    Xdr result(reply, request);
    STRATA_EXPECT(result.Word() == 42 && result.Word() == 1 && result.Word() == 0);
    STRATA_EXPECT(result.Wide() == 0 && result.Word() == 0 && result.Word() == 0 && result.valid_);
    return result;
}

/**
 * @brief Validate MOUNT, LOOKUP, WRITE, READ and FSSTAT on a private volume.
 * @param file Fresh volume path under the disposable directory.
 */
void Exercise(const std::filesystem::path& file) {
    Volume volume;
    STRATA_EXPECT(volume.Attach(file) == 0);
    auto fd = volume.Open("/hello", O_CREAT | O_RDWR);
    STRATA_EXPECT(fd >= 0 && volume.Close(fd) == 0);
    Platform::MountTree tree(&volume);
    Platform::Nfs       server(tree);
    std::string         request, reply;
    Request(request, 1, 0).PutBytes("/");
    auto mount = Call(server, request, reply);
    STRATA_EXPECT(mount.Word() == 8 && mount.Wide() == 1);
    STRATA_EXPECT(mount.Word() == 1 && mount.Word() == 1 && mount.Done());

    Request(request, 3, 1).PutBytes("hello");
    auto lookup = Call(server, request, reply);
    STRATA_EXPECT(lookup.Word() == 8);
    auto id = lookup.Wide();
    STRATA_EXPECT(id > 1 && lookup.valid_);

    /*
     * A truncated write must be rejected before any content becomes visible.
     */
    auto write = Request(request, 7, id);
    write.PutWide(0);
    write.Put(3);
    write.Put(0);
    write.PutBytes("abc");
    STRATA_EXPECT(!server.Dispatch(std::string_view(request).substr(0, request.size() - 1), reply));
    Version info;
    STRATA_EXPECT(volume.Stat("/hello", info) == 0 && info.size_ == 0);
    auto written = Call(server, request, reply);
    STRATA_EXPECT(written.Wide() == 0 && written.Word() == 3 && written.Word() == 0);
    written.Wide();
    STRATA_EXPECT(written.Done());

    auto read = Request(request, 6, id);
    read.PutWide(0);
    read.Put(4);
    auto data = Call(server, request, reply);
    STRATA_EXPECT(data.Word() == 0 && data.Word() == 3 && data.Word() == 1);
    STRATA_EXPECT(data.Opaque() == "abc" && data.Done());

    Request(request, 18, 1);
    auto space = Call(server, request, reply);
    STRATA_EXPECT(space.Word() == 0 && space.Wide() == (1ULL << 50));
    auto remaining = space.Wide();
    STRATA_EXPECT(remaining <= (1ULL << 50) - 3 && space.Wide() == remaining);
    STRATA_EXPECT(space.Wide() == 10000000 && space.Wide() == 9999999 && space.Wide() == 9999999);
    STRATA_EXPECT(space.Word() == 1 && space.Done());
}

}

/**
 * @brief Run the macOS protocol checks in an isolated temporary directory.
 * @return Zero once the test volume has been closed and removed.
 */
int main() {
    std::printf("FSKit extension enabled=%d\n", Platform::FsKitEnabled());
    /*
     * Only absence of the selected bridge permits the alternate local transport.
     */
    for (int error : {ENOTSUP, ENODEV, ENOSYS, ENXIO, ENOENT, EOPNOTSUPP}) {
        STRATA_EXPECT(Platform::CanFallbackToNfs(error));
    }
    for (int error : {0, EBUSY, EIO, EINVAL, EPERM, EACCES, ENOMEM}) {
        STRATA_EXPECT(!Platform::CanFallbackToNfs(error));
    }
    auto root = std::filesystem::temp_directory_path() /
                ("strata-macos-" + std::to_string(std::random_device{}()));
    STRATA_EXPECT(std::filesystem::create_directory(root));
    Exercise(root / "volume");
    STRATA_EXPECT(std::filesystem::remove(root / "volume") && std::filesystem::remove(root));
    return 0;
}

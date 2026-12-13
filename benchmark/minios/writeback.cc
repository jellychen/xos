/**
 * @file writeback.cc
 * @brief Tests alternating snapshot slots, sector counts and failure recovery.
 */

#include "drivers/virtio-block.h"
#include "fs/disk.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace XOS::MiniOS::Detail {

namespace {

alignas(kSectorBytes) unsigned char g_disk[2 * 1024 * 1024];
unsigned  g_sectors;
unsigned  g_step;
unsigned  g_failStep;
bool      g_offline;
bool      g_cutPower;
Inode     g_nodes[kInodeCount]{};
FileArena g_data{};

/**
 * @brief Fails either one particular request or every request.
 */
bool Available() {
    ++g_step;
    return !g_offline && g_step != g_failStep;
}

}  // namespace

uint64_t GetBlockCapacity() noexcept {
    return sizeof(g_disk) / kSectorBytes;
}

bool TransferBlocks(uint64_t sector, void* buffer, unsigned count, bool write) noexcept {
    assert(sector + count <= GetBlockCapacity());
    if (!Available()) {
        return false;
    }

    auto* target = g_disk + sector * kSectorBytes;
    if (write) {
        /*
         * Cut power during the first payload transfer, after invalidating
         * the inactive header and writing its metadata but before publication.
         */
        if (g_cutPower && g_step == 4) {
            assert(count > 1);
            std::memcpy(target, buffer, kSectorBytes);
            g_offline = true;
            return false;
        }
        std::memcpy(target, buffer, count * kSectorBytes);
        g_sectors += count;
    } else {
        std::memcpy(buffer, target, count * kSectorBytes);
    }
    return true;
}

bool FlushBlockDevice() noexcept {
    return Available();
}

}  // namespace XOS::MiniOS::Detail

int main() {
    using namespace XOS::MiniOS::Detail;
    assert(!MountSnapshot(g_nodes, g_data));
    g_nodes[0].kind_   = kDirectory;
    g_nodes[0].linked_ = 1;
    for (unsigned i = 1; i <= 2; ++i) {
        g_nodes[i].kind_    = kRegular;
        g_nodes[i].linked_  = 1;
        g_nodes[i].name_[0] = static_cast<char>('a' + i);
    }

    /*
     * The second inode crosses a packed page boundary just 17 bytes in.
     */
    constexpr unsigned prefix = kFileBlock - 17;
    g_nodes[1].size_          = prefix;
    g_nodes[2].size_          = kStorageBytes - prefix;
    g_nodes[2].data_offset_   = prefix;
    for (unsigned i = 0; i < kStorageBytes; ++i) {
        g_data[i] = static_cast<unsigned char>(i);
    }
    for (unsigned i = 0; i < 2; ++i) {
        g_sectors = 0;
        assert(CommitSnapshot(g_nodes, g_data));
        assert(g_sectors == 520);
    }
    g_data[kFileBlock - 1] = 42;
    g_data[kFileBlock]     = 43;
    MarkSnapshotWrite(g_nodes, 2, 16, 2);
    g_sectors = 0;
    assert(CommitSnapshot(g_nodes, g_data) && g_sectors == 24);
    g_data[kStorageBytes - 1] = 66;
    MarkSnapshotWrite(g_nodes, 2, g_nodes[2].size_ - 1, 1);
    g_sectors = 0;
    assert(CommitSnapshot(g_nodes, g_data) && g_sectors == 32);

    /*
     * Fail header invalidation, each barrier, metadata, data and publication.
     */
    for (unsigned step = 1; step <= 7; ++step) {
        g_data[7] = static_cast<unsigned char>(step);
        MarkSnapshotWrite(g_nodes, 1, 7, 1);
        g_step     = 0;
        g_failStep = step;
        assert(CommitSnapshot(g_nodes, g_data));
        assert(g_step >= step + 7);
    }
    g_failStep = 0;
    g_offline  = true;
    g_step     = 0;
    g_data[7]  = 91;
    MarkSnapshotWrite(g_nodes, 1, 7, 1);
    assert(!CommitSnapshot(g_nodes, g_data) && g_step == 2);
    g_offline = false;
    g_sectors = 0;
    assert(CommitSnapshot(g_nodes, g_data) && g_sectors == 16);
    constexpr unsigned rounds = 32;
    g_sectors                 = 0;
    auto start                = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < rounds; ++i) {
        ++g_data[7];
        MarkSnapshotWrite(g_nodes, 1, 7, 1);
        assert(CommitSnapshot(g_nodes, g_data));
    }
    const auto duration = std::chrono::steady_clock::now() - start;
    assert(g_sectors == 16 * rounds);
    FileArena recovered{};
    assert(MountSnapshot(g_nodes, recovered) == kStorageBytes);
    assert(!std::memcmp(recovered, g_data, kStorageBytes));

    /*
     * The NIC loans at most three sectors. A one-byte displacement before a
     * sector boundary must not publish the surrounding other-file bytes.
     */
    alignas(kSectorBytes) uint8_t window[3 * kSectorBytes]{};
    const int displacement = ReadSnapshotWindow(g_nodes, 2, 16, 1024, window, sizeof(window));
    assert(displacement == 511);
    assert(!std::memcmp(window + displacement, g_data + prefix + 16, 1024));
    assert(ReadSnapshotWindow(g_nodes, 2, 16, 1024, window, sizeof(window) - 1) < 0);
    assert(ReadSnapshotWindow(g_nodes, 2, g_nodes[2].size_ - 1, 2, window, sizeof(window)) < 0);
    g_offline = true;
    assert(ReadSnapshotWindow(g_nodes, 2, 16, 1024, window, sizeof(window)) < 0);
    g_offline = false;
    assert(ReadSnapshotWindow(g_nodes, 2, 16, 1024, window, sizeof(window)) == displacement);

    /*
     * Discard the uncommitted in-memory edit. A fresh mount must select
     * exactly the previous complete generation after a torn payload write.
     */
    g_data[7] ^= 0xff;
    MarkSnapshotWrite(g_nodes, 1, 7, 1);
    g_step     = 0;
    g_cutPower = true;
    assert(!CommitSnapshot(g_nodes, g_data) && g_offline && g_step == 5);
    g_cutPower = false;
    g_offline  = false;
    g_data[7] ^= 0xff;
    std::memset(recovered, 0, sizeof(recovered));
    assert(MountSnapshot(g_nodes, recovered) == kStorageBytes);
    assert(!std::memcmp(recovered, g_data, kStorageBytes));
    std::printf(
        "Snapshot writeback: 520 -> 16 sectors, %.0f ns/sync, retry and torn-write recovery PASS\n",
        std::chrono::duration<double, std::nano>(duration).count() / rounds);
}

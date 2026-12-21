/**
 * @file volume.cc
 * @brief Reject malformed trees before publishing even the first valid child.
 */

#include "abi/syscall.h"
#include "fs/volume.h"

#include <cassert>
#include <cstring>
#include <initializer_list>

namespace XOS::MiniOS::Detail {

namespace {

FileArena g_data;
Inode     g_tree[kInodeCount];
Inode     g_live[kInodeCount];

/**
 * @brief Encode deliberately malformed trees with valid checksums.
 * @param error Expected decoder status.
 * @param limit Exclusive slot limit.
 * @param used Occupied payload bytes.
 */
void Check(int error, unsigned limit = kInodeCount, unsigned used = 256) {
    g_live[2].size_ = VolumeBytes(1, g_tree);
    assert(g_live[2].size_ + 16 <= used);
    EncodeVolume(1, g_tree, g_data, g_data + 16);
    Inode before[kInodeCount];
    std::memcpy(before, g_live, sizeof(before));
    unsigned cursor = used;
    assert(DecodeVolume(1, 2, g_live, limit, g_data, cursor) == error);
    if (error) {
        assert(cursor == used && !std::memcmp(before, g_live, sizeof(before)));
    } else {
        assert(cursor == used + 3 && !std::memcmp(g_data + used, "abc", 3));
        assert(g_live[3].parent_ == 4 && g_live[4].parent_ == 1);
        assert(g_live[3].reserved_ == 1 && g_live[4].reserved_ == 1);
    }
}

}  // namespace

void TestVolume() {
    g_live[1].kind_        = kDirectory;
    g_live[2].kind_        = kRegular;
    g_live[2].data_offset_ = 16;
    std::memcpy(g_data, "abc", 3);
    g_tree[3] = {3, 0, 5, 0600, kRegular, 1, "a", 1};
    g_tree[5] = {0, 0, 1, 0700, kDirectory, 1, "a", 1};
    Check(-Abi::kNoSpace, 4);
    Check(-Abi::kNoSpace, kInodeCount, kStorageBytes - 2);
    for (unsigned parent : {3u, 5u, 7u}) {
        g_tree[5].parent_ = parent;
        Check(-Abi::kInvalid);
    }
    g_tree[5].parent_ = 1;
    g_tree[3].parent_ = 1;
    Check(-Abi::kInvalid);
    g_tree[3].parent_  = 5;
    g_tree[5].name_[0] = '/';
    Check(-Abi::kInvalid);
    g_tree[5].name_[0] = 'a';
    /*
     * Persist an empty literal without allocating payload bytes. An embedded
     * NUL in a nonempty payload must still invalidate the entire volume.
     */
    g_tree[6] = {1, 3, 1, 0777, kSymbolicLink, 1, "empty", 1};
    Check(-Abi::kInvalid);
    g_tree[6].size_ = 0;
    Check(0);
    assert(g_live[5].kind_ == kSymbolicLink && !g_live[5].size_);
}

}  // namespace XOS::MiniOS::Detail

int main() {
    XOS::MiniOS::Detail::TestVolume();
}

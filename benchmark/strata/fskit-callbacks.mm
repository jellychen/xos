/**
 * @file fskit-callbacks.mm
 * @brief Exercise real FSKit callback classes over a local socket pair without mounting.
 */

#include <components/strata/fs/dev-cxx.h>
#include <components/strata/platform/macos/native/channel.h>
#include <components/strata/platform/macos/native/service.h>

#import "../../components/strata/platform/macos/native/extension/file-system.h"
#import "../../components/strata/platform/macos/native/extension/volume.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <string_view>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <sys/socket.h>
#include <unistd.h>

/**
 * @brief Mimic a bounded kernel directory packer without constructing one privately.
 */
@interface NXREntries : NSObject {
@public
    /**
     * @brief Last cookie and a short page of accepted names.
     */
    FSDirectoryCookie          cookie_;
    NSMutableArray<NSString*>* names_;
}
@end

@implementation NXREntries

/**
 * @brief Stop after one accepted entry to force resume handling.
 * @param name Child name.
 * @param type Child type.
 * @param identity Mount-scoped file ID.
 * @param next Resume cookie.
 * @param attributes Optional metadata.
 * @return YES if there was room for this record.
 */
- (BOOL)packEntryWithName:(FSFileName*)name
                 itemType:(FSItemType)type
                   itemID:(FSItemID)identity
               nextCookie:(FSDirectoryCookie)next
               attributes:(FSItemAttributes*)attributes {
    if (names_.count) {
        return NO;
    }
    [names_ addObject:name.string];
    cookie_ = next;
    return YES;
}

@end

namespace {

using namespace XOS::Strata;
using Dev::Status;

/**
 * @brief Report which callback contract failed.
 * @param ok Test condition.
 * @param line Source line of the assertion.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "FSKit callback failure at line %d, errno=%d\n", line, errno);
        std::abort();
    }
}

#define VERIFY_NATIVE(value) Check((value), __LINE__)

/**
 * @brief Construct one direct child name.
 * @param value UTF-8 test name.
 * @return Framework filename.
 */
FSFileName* Name(const char* value) {
    return [FSFileName nameWithCString:value];
}

/**
 * @brief Perform lookup or exclusive creation and check the reported error.
 * @param volume Native volume object.
 * @param parent Active directory.
 * @param name Child name.
 * @param type Use unknown for lookup.
 * @param expected Expected POSIX status.
 * @return Returned FSKit object or nil on expected error.
 */
FSItem* Child(
    NXRStrataVolume* volume,
    FSItem*          parent,
    const char*      name,
    FSItemType       type     = FSItemTypeUnknown,
    int              expected = 0) {
    __block FSItem* child = nil;
    __block int     count = 0;
    auto            reply = ^(FSItem* item, FSFileName* actual, NSError* error) {
      if (error.code != expected) {
          std::fprintf(stderr, "name=%s expected=%d error=%ld\n", name, expected, (long)error.code);
      }
      VERIFY_NATIVE(error.code == expected && (!!item == !expected));
      VERIFY_NATIVE(expected || [actual.data isEqualToData:Name(name).data]);
      child = item;
      ++count;
    };
    if (type == FSItemTypeUnknown) {
        [volume lookupItemNamed:Name(name) inDirectory:parent replyHandler:reply];
    } else {
        FSItemSetAttributesRequest* attributes = [FSItemSetAttributesRequest new];
        attributes.mode                        = type == FSItemTypeDirectory ? 0755 : 0644;
        [volume createItemNamed:Name(name)
                           type:type
                    inDirectory:parent
                     attributes:attributes
                   replyHandler:reply];
    }
    VERIFY_NATIVE(count == 1);
    return child;
}

/**
 * @brief Require exact bytes and an EOF-shortened return from the native reader.
 * @param volume Native volume.
 * @param item Open file.
 * @param bytes Expected contents.
 */
void Read(NXRStrataVolume* volume, FSItem* item, NSData* bytes) {
    NSMutableData* output = [NSMutableData dataWithLength:bytes.length + 11];
    __block int    count  = 0;
    [volume
        readFromFile:item
              offset:0
              length:output.length
          intoBuffer:(id)output
        replyHandler:^(size_t amount, NSError* error) {
          VERIFY_NATIVE(
              !error && amount == bytes.length && !std::memcmp(output.bytes, bytes.bytes, amount));
          ++count;
        }];
    VERIFY_NATIVE(count == 1);
}

/**
 * @brief Activate a fresh adapter and look up the writable workspace.
 * @param volume Volume connected to a single session.
 * @return Mounted root of the callback fixture.
 */
FSItem* Activate(NXRStrataVolume* volume) {
    __block FSItem* root = nil;
    [volume activateWithOptions:(id)[NSObject new]
                   replyHandler:^(FSItem* node, NSError* error) {
                     VERIFY_NATIVE(node && !error);
                     root = node;
                   }];
    VERIFY_NATIVE(
        root && volume.maximumNameLength == 255 && volume.volumeStatistics.totalBytes > 0);
    return root;
}

/**
 * @brief Exercise independent workspaces, replacement and old open descriptors.
 * @param volume Native volume on the socket pair.
 * @param readOnly Whether to verify mutation refusal.
 */
void Exercise(NXRStrataVolume* volume, bool readOnly) {
    FSItem* root = Activate(volume);
    FSItem* work = Child(volume, root, "work");
    if (readOnly) {
        Child(volume, work, "refused", FSItemTypeFile, EROFS);
        Read(volume, Child(volume, work, "note"), [@"new" dataUsingEncoding:NSUTF8StringEncoding]);
        return;
    }
    Child(volume, root, "forbidden", FSItemTypeDirectory, EROFS);
    Child(volume, work, "../escape", FSItemTypeFile, EINVAL);
    Child(volume, work, "link", FSItemTypeSymlink, ENOTSUP);
    FSItem* second = Child(volume, root, "other");
    FSItem* folder = Child(volume, work, "dir", FSItemTypeDirectory);
    FSItem* old    = Child(volume, folder, "file", FSItemTypeFile);
    VERIFY_NATIVE(old == Child(volume, folder, "file"));
    Child(volume, folder, "file", FSItemTypeFile, EEXIST);

    auto ok = ^(NSError* error) {
      VERIFY_NATIVE(!error);
    };
    auto moved = ^(FSFileName* name, NSError* error) {
      VERIFY_NATIVE(!error && name);
    };
    [volume openItem:old withModes:FSVolumeOpenModesWrite replyHandler:ok];
    NSMutableData* large = [NSMutableData dataWithLength:1024 * 1024 + 53];
    for (NSUInteger i = 0; i < large.length; ++i) {
        static_cast<unsigned char*>(large.mutableBytes)[i] =
            static_cast<unsigned char>((i * 23) ^ (i >> 15));
    }
    [volume writeContents:large
                   toFile:old
                 atOffset:0
             replyHandler:^(size_t n, NSError* error) {
               VERIFY_NATIVE(n == large.length && !error);
             }];
    [volume renameItem:folder
           inDirectory:work
                 named:Name("dir")
             toNewName:Name("moved")
           inDirectory:work
              overItem:nil
          replyHandler:moved];
    VERIFY_NATIVE(folder == Child(volume, work, "moved"));
    Read(volume, old, large);
    [volume renameItem:old
           inDirectory:folder
                 named:Name("file")
             toNewName:Name("bad")
           inDirectory:second
              overItem:nil
          replyHandler:^(FSFileName* name, NSError* error) {
            VERIFY_NATIVE(!name && error.code == EXDEV);
          }];
    [volume renameItem:old
           inDirectory:folder
                 named:Name("file")
             toNewName:Name("note")
           inDirectory:work
              overItem:nil
          replyHandler:moved];
    [volume removeItem:folder named:Name("moved") fromDirectory:work replyHandler:ok];

    FSItem* draft = Child(volume, work, "draft", FSItemTypeFile);
    NSData* text  = [@"new tail" dataUsingEncoding:NSUTF8StringEncoding];
    [volume writeContents:text
                   toFile:draft
                 atOffset:0
             replyHandler:^(size_t n, NSError* error) {
               VERIFY_NATIVE(n == text.length && !error);
             }];
    FSItemSetAttributesRequest* changes = [FSItemSetAttributesRequest new];
    changes.size                        = 3;
    changes.mode                        = 0600;
    [volume setAttributes:changes
                   onItem:draft
             replyHandler:^(FSItemAttributes* attrs, NSError* error) {
               VERIFY_NATIVE(!error && attrs.size == 3 && attrs.mode == 0600);
             }];
    [volume renameItem:draft
           inDirectory:work
                 named:Name("draft")
             toNewName:Name("note")
           inDirectory:work
              overItem:old
          replyHandler:moved];
    Read(volume, old, large);
    Read(volume, Child(volume, work, "note"), [@"new" dataUsingEncoding:NSUTF8StringEncoding]);
    [volume closeItem:old keepingModes:static_cast<FSVolumeOpenModes>(0) replyHandler:ok];
    [volume reclaimItem:old replyHandler:ok];
    [volume closeItem:draft keepingModes:static_cast<FSVolumeOpenModes>(0) replyHandler:ok];

    FSItem* removed = Child(volume, work, "reuse", FSItemTypeFile);
    [volume removeItem:removed named:Name("reuse") fromDirectory:work replyHandler:ok];
    FSItem* again = Child(volume, work, "reuse", FSItemTypeFile);
    VERIFY_NATIVE(again != removed);
    [volume removeItem:removed
                 named:Name("reuse")
         fromDirectory:work
          replyHandler:^(NSError* error) {
            VERIFY_NATIVE(error.code == ESTALE);
          }];
    VERIFY_NATIVE(again == Child(volume, work, "reuse"));
    [volume removeItem:again named:Name("reuse") fromDirectory:work replyHandler:ok];

    NXREntries*                 sink     = [NXREntries new];
    __block FSDirectoryVerifier verifier = FSDirectoryVerifierInitial;
    for (NSString* expected in @[ @".", @"..", @"note", @"" ]) {
        sink->names_ = [NSMutableArray array];
        [volume enumerateDirectory:work
                  startingAtCookie:sink->cookie_
                          verifier:verifier
               providingAttributes:nil
                       usingPacker:(id)sink
                      replyHandler:^(FSDirectoryVerifier current, NSError* error) {
                        VERIFY_NATIVE(!error && current);
                        verifier = current;
                      }];
        VERIFY_NATIVE(
            expected.length ? [sink->names_.firstObject isEqualToString:expected]
                            : sink->names_.count == 0);
    }
    [volume synchronizeWithFlags:FSSyncFlagsWait replyHandler:ok];
    [volume deactivateWithOptions:static_cast<FSDeactivateOptions>(0) replyHandler:ok];
}

/**
 * @brief Independent callback workload, explicitly excluding kernel dispatch and Finder.
 */
struct Burst {
    /**
     * @brief Reproducible file bodies generated before the timer starts.
     */
    const std::vector<std::string>& data_;

    /**
     * @brief Request a synchronous barrier before every close.
     */
    bool per_file_;

    /**
     * @brief Wall times in milliseconds, including and excluding the final sync.
     */
    double write_ms_ = 0, sync_ms_ = 0;

    /**
     * @brief Individual file latencies in microseconds.
     */
    std::vector<double> samples_;
};

/**
 * @brief Exercise the real extension methods against the host over a socket pair.
 * @param volume In-process FSKit adapter.
 * @param burst Deterministic file set and output samples.
 */
void WriteBurst(NXRStrataVolume* volume, Burst& burst) {
    using Clock  = std::chrono::steady_clock;
    FSItem* work = Child(volume, Activate(volume), "work");
    auto    ok   = ^(NSError* error) {
      VERIFY_NATIVE(!error);
    };
    burst.samples_.reserve(burst.data_.size());
    const auto start = Clock::now();
    for (std::size_t i = 0; i < burst.data_.size(); ++i) {
        const auto before = Clock::now();
        @autoreleasepool {
            const auto& data  = burst.data_[i];
            auto*       bytes = [NSData dataWithBytesNoCopy:const_cast<char*>(data.data())
                                                     length:data.size()
                                               freeWhenDone:NO];
            FSItem*     file  = Child(volume, work, std::to_string(i).c_str(), FSItemTypeFile);
            [volume openItem:file withModes:FSVolumeOpenModesWrite replyHandler:ok];
            __block bool written = false;
            [volume writeContents:bytes
                           toFile:file
                         atOffset:0
                     replyHandler:^(size_t n, NSError* error) {
                       VERIFY_NATIVE(n == bytes.length && !error);
                       written = true;
                     }];
            VERIFY_NATIVE(written);
            if (burst.per_file_) {
                [volume synchronizeWithFlags:FSSyncFlagsWait replyHandler:ok];
            }
            [volume closeItem:file keepingModes:static_cast<FSVolumeOpenModes>(0) replyHandler:ok];
            [volume reclaimItem:file replyHandler:ok];
        }
        burst.samples_.push_back(
            std::chrono::duration<double, std::micro>(Clock::now() - before).count());
    }
    const auto end = Clock::now();
    [volume synchronizeWithFlags:FSSyncFlagsWait replyHandler:ok];
    burst.write_ms_ = std::chrono::duration<double, std::milli>(end - start).count();
    burst.sync_ms_  = std::chrono::duration<double, std::milli>(Clock::now() - end).count();
    [volume deactivateWithOptions:static_cast<FSDeactivateOptions>(0) replyHandler:ok];
}

/**
 * @brief Connect the framework adapter to the real host dispatcher without system installation.
 * @param catalog Open multi-workspace volume.
 * @param readOnly Whether to forbid mutations.
 * @param burst Optional small-file measurements without system mounting.
 */
void Connect(Dev::WorkspaceVolume& catalog, bool readOnly, Burst* burst = nullptr) {
    Platform::MountTree tree(nullptr);
    VERIFY_NATIVE(!tree.Bind(catalog));
    int pair[2];
    VERIFY_NATIVE(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    std::thread server([&] {
        Platform::Native::Service service(tree);
        VERIFY_NATIVE(!Platform::Native::Configure(pair[0]));
        int error = 0;
        while (!(error = service.Step(pair[0]))) {
        }
        VERIFY_NATIVE(error == ECONNRESET && !service.Finish());
        close(pair[0]);
    });
    @autoreleasepool {
        NXRStrataVolume* volume = [[NXRStrataVolume alloc] initWithVolumeID:[FSVolumeIdentifier new]
                                                                 volumeName:Name("Strata")];
        VERIFY_NATIVE(![volume Attach:pair[1] readOnly:readOnly]);
        if (burst) {
            WriteBurst(volume, *burst);
        } else {
            Exercise(volume, readOnly);
        }
        shutdown(pair[1], SHUT_RDWR);
    }
    server.join();
}

/**
 * @brief Rotate barrier policies across fresh containers and verify every stored byte.
 */
void SmallFiles() {
    std::mt19937             generator(6318);
    std::vector<std::string> data(1000, std::string(4096, '\0'));
    for (auto& body : data) {
        for (char& byte : body) {
            byte = static_cast<char>(generator());
        }
    }
    std::puts(
        "path,round,sync_policy,files,bytes_each,write_ms,final_sync_ms,files_per_s,p50_us,p99_us,"
        "verified");
    for (int round = 0; round < 3; ++round) {
        for (int mode = 0; mode < 2; ++mode) {
            char folder[] = "/private/tmp/strata-callbacks-XXXXXXXX";
            VERIFY_NATIVE(mkdtemp(folder));
            const auto           path = std::filesystem::path(folder) / "volume";
            Dev::WorkspaceVolume catalog;
            VERIFY_NATIVE(catalog.Open(path) == Status::SUCCESS);
            VERIFY_NATIVE(catalog.CreateWorkspace("work") == Status::SUCCESS);
            Burst burst{.data_ = data, .per_file_ = (mode + round) % 2 != 0};
            Connect(catalog, false, &burst);
            VERIFY_NATIVE(catalog.Shutdown() == Status::SUCCESS);
            VERIFY_NATIVE(catalog.Open(path) == Status::SUCCESS);
            Dev::Workspace reader;
            VERIFY_NATIVE(reader.Open(catalog, "work") == Status::SUCCESS);
            std::vector<unsigned char> bytes;
            for (std::size_t i = 0; i < data.size(); ++i) {
                VERIFY_NATIVE(reader.ReadFile("/" + std::to_string(i), bytes) == Status::SUCCESS);
                VERIFY_NATIVE(
                    bytes.size() == data[i].size() &&
                    !std::memcmp(bytes.data(), data[i].data(), bytes.size()));
            }
            VERIFY_NATIVE(reader.VerifyStorage() == Status::SUCCESS);
            VERIFY_NATIVE(reader.Shutdown() == Status::SUCCESS);
            VERIFY_NATIVE(catalog.Shutdown() == Status::SUCCESS);
            std::error_code error;
            std::filesystem::remove_all(folder, error);
            VERIFY_NATIVE(!error);
            auto& samples = burst.samples_;
            std::sort(samples.begin(), samples.end());
            std::printf(
                "FSKit-callbacks-only,%d,%s,%zu,%zu,%.3f,%.3f,%.2f,%.2f,%.2f,pass\n",
                round + 1,
                burst.per_file_ ? "each" : "end",
                data.size(),
                data[0].size(),
                burst.write_ms_,
                burst.sync_ms_,
                1000 * data.size() / (burst.write_ms_ + burst.sync_ms_),
                samples[samples.size() / 2 - 1],
                samples[samples.size() * 99 / 100 - 1]);
            std::fflush(stdout);
        }
    }
}

}

/**
 * @brief Test resource recognition and verify the saved result through the developer API.
 * @param argc Argument count including executable.
 * @param argv Optional --small-files invokes the unmounted adapter benchmark.
 * @return Zero when every callback and reopen check passes.
 */
int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc == 2 && std::string_view(argv[1]) == "--small-files") {
            SmallFiles();
            return 0;
        }
        if (argc != 1) {
            return 2;
        }
        NXRStrataFileSystem* system = [NXRStrataFileSystem new];
        for (NSString* source in @[
                 @"strata://B6B53EAB-E47B-4454-811A-A56160CB6E18",
                 @"strata://invalid",
                 @"strata://B6B53EAB-E47B-4454-811A-A56160CB6E18/path"
             ]) {
            auto* resource =
                [[FSGenericURLResource alloc] initWithURL:[NSURL URLWithString:source]];
            [system probeResource:resource
                     replyHandler:^(FSProbeResult* result, NSError* error) {
                       VERIFY_NATIVE(!error && (!!result.containerID == (source.length == 45)));
                     }];
        }
        char folder[] = "/private/tmp/strata-native-XXXXXXXX";
        VERIFY_NATIVE(mkdtemp(folder));
        const auto           path = std::filesystem::path(folder) / "container";
        Dev::WorkspaceVolume directory;
        VERIFY_NATIVE(directory.Open(path) == Status::SUCCESS);
        VERIFY_NATIVE(directory.CreateWorkspace("work") == Status::SUCCESS);
        VERIFY_NATIVE(directory.CreateWorkspace("other") == Status::SUCCESS);
        Connect(directory, false);
        VERIFY_NATIVE(directory.Shutdown() == Status::SUCCESS);
        VERIFY_NATIVE(directory.Open(path) == Status::SUCCESS);
        Connect(directory, true);
        Dev::Workspace reader;
        VERIFY_NATIVE(reader.Open(directory, "work") == Status::SUCCESS);
        VERIFY_NATIVE(reader.VerifyStorage() == Status::SUCCESS);
        VERIFY_NATIVE(
            reader.Shutdown() == Status::SUCCESS && directory.Shutdown() == Status::SUCCESS);
        std::error_code error;
        std::filesystem::remove_all(folder, error);
        VERIFY_NATIVE(!error);
        std::puts("Native FSKit callbacks, IPC, workspace isolation and reopen verified");
    }
    return 0;
}

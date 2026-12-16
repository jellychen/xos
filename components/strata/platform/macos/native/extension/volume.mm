/**
 * @file volume.mm
 * @brief Translate Apple FSKit callbacks into ordered Strata operations.
 */

#import "volume.h"

#import "item.h"
#include "../client.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using namespace XOS::Strata::Platform::Native;

/**
 * @brief Preserve POSIX failures across the FSKit reply boundary.
 * @param error Positive errno or zero.
 * @return Nil on success.
 */
NSError* Failure(int error) {
    return error ? [NSError errorWithDomain:NSPOSIXErrorDomain code:error userInfo:nil] : nil;
}

/**
 * @brief Preserve raw component bytes independently of Foundation object lifetimes.
 * @param name FSKit name valid for the current callback.
 * @return A single component with no Unicode conversion or C-string truncation.
 */
std::string Bytes(FSFileName* name) {
    NSData* data = name.data;
    return data.length ? std::string(static_cast<const char*>(data.bytes), data.length)
                       : std::string{};
}

/**
 * @brief Retrieve the immutable identity assigned by the host.
 * @param item Item previously returned by this volume or nil for no replacement.
 * @return Zero for absent or foreign items.
 */
std::uint64_t Key(FSItem* item) {
    return [item isKindOfClass:NXRStrataItem.class] ? ((NXRStrataItem*)item)->identity_ : 0;
}

/**
 * @brief Build FSKit attributes without claiming unsupported timestamps or xattrs.
 * @param message Verified stat or directory record.
 * @return A new attributes object retained by the caller as needed.
 */
FSItemAttributes* Attributes(const Message& message) {
    FSItemAttributes* values    = [FSItemAttributes new];
    const BOOL        directory = S_ISDIR(message.mode_);
    values.fileID               = static_cast<FSItemID>(message.item_);
    values.parentID             = static_cast<FSItemID>(message.parent_);
    values.type                 = directory ? FSItemTypeDirectory : FSItemTypeFile;
    values.linkCount            = directory ? 2 : 1;
    values.mode                 = message.mode_ & 0777;
    values.uid                  = geteuid();
    values.gid                  = getegid();
    values.flags                = 0;
    values.size                 = message.size_;
    values.allocSize            = message.size_;
    values.modifyTime = timespec{message.time_ / 1000000, (message.time_ % 1000000) * 1000};
    values.changeTime = values.modifyTime;
    return values;
}

/**
 * @brief Issue bounded positional transfers without copying the framework buffers.
 * @param client Live extension connection.
 * @param item File identity.
 * @param offset Nonnegative starting byte position.
 * @param length Transfer length.
 * @param input Borrowed bytes for a write or null for a read.
 * @param output Writable bytes for a read or null for a write.
 * @param total Receives completed byte count.
 * @return Zero or a positive POSIX error.
 */
int Transfer(
    Client&      client,
    FSItem*      item,
    off_t        offset,
    std::size_t  length,
    const char*  input,
    char*        output,
    std::size_t& total) {
    if (offset < 0 || length > static_cast<std::size_t>(INT64_MAX - offset) ||
        (length && !input && !output)) {
        return EINVAL;
    }
    while (total < length) {
        const auto part = std::min<std::size_t>(length - total, Message::limit_);
        Message    message{
            .op_     = input ? Operation::WRITE : Operation::READ,
            .item_   = Key(item),
            .offset_ = offset + static_cast<off_t>(total),
            .size_   = static_cast<std::int64_t>(part)};
        const int error = input ? client.Call(message, {input + total, part})
                                : client.Call(message, {}, output + total, part);
        if (error) {
            return error;
        }
        if (message.size_ < 0 || static_cast<std::size_t>(message.size_) > part ||
            (!input && message.length_ != message.size_) || (input && !message.size_)) {
            return EIO;
        }
        total += static_cast<std::size_t>(message.size_);
        if (static_cast<std::size_t>(message.size_) < part) {
            break;
        }
    }
    return 0;
}

}

/**
 * @brief Maintain one object per kernel vnode and one ordered client per volume.
 */
@implementation NXRStrataVolume {
    /**
     * @brief Own the sole local channel until unload.
     */
    Client client_;

    /**
     * @brief Map host identities to FSKit objects until reclaim.
     */
    NSMutableDictionary<NSNumber*, NXRStrataItem*>* nodes_;

    /**
     * @brief Read-only load policy retained across activation.
     */
    BOOL read_only_;
}

/**
 * @brief Keep lookups of one inode attached to one kernel object.
 * @param message Server attributes including the item type and identity.
 * @return An object owned by the volume until reclaim.
 */
- (NXRStrataItem*)Bind:(const Message&)message {
    NSNumber*      key  = @(message.item_);
    NXRStrataItem* item = nodes_[key];
    if (!item) {
        item             = [NXRStrataItem new];
        item->identity_  = message.item_;
        item->directory_ = S_ISDIR(message.mode_);
        nodes_[key]      = item;
    }
    return item;
}

/**
 * @brief Take ownership of the connection and validate the mounted root.
 * @param socket Connected endpoint.
 * @param readOnly Requested resource policy.
 * @return Zero or a positive errno.
 */
- (int)Attach:(int)socket readOnly:(BOOL)readOnly {
    if (const int error = client_.Attach(socket)) {
        return error;
    }
    read_only_ = readOnly;
    nodes_     = [NSMutableDictionary new];
    Message root;
    if (const int error = client_.Call(root)) {
        return error;
    }
    if (root.item_ != Message::root_ || !S_ISDIR(root.mode_)) {
        return EPROTO;
    }
    [self Bind:root];
    return 0;
}

/**
 * @brief Report the single-link namespace.
 * @return One supported name per file.
 */
- (NSInteger)maximumLinkCount {
    return 1;
}

/**
 * @brief Limit untrusted components at the kernel boundary.
 * @return Maximum name length in bytes.
 */
- (NSInteger)maximumNameLength {
    return 255;
}

/**
 * @brief Expose the mounting user's ownership only.
 * @return YES to restrict ownership changes.
 */
- (BOOL)restrictsOwnershipChanges {
    return YES;
}

/**
 * @brief Never silently alias an overlong name.
 * @return NO to reject invalid names.
 */
- (BOOL)truncatesLongNames {
    return NO;
}

/**
 * @brief Advertise only native features implemented by this adapter.
 * @return Capabilities for this volume.
 */
- (FSVolumeSupportedCapabilities*)supportedVolumeCapabilities {
    FSVolumeSupportedCapabilities* capabilities = [FSVolumeSupportedCapabilities new];
    capabilities.caseFormat                     = FSVolumeCaseFormatSensitive;
    capabilities.supports64BitObjectIDs         = YES;
    capabilities.supports2TBFiles               = YES;
    capabilities.supportsSparseFiles            = YES;
    capabilities.doesNotSupportImmutableFiles   = YES;
    return capabilities;
}

/**
 * @brief Query volume and file limits from the owning engine.
 * @return Capacity report with no available space on transport failure.
 */
- (FSStatFSResult*)volumeStatistics {
    FSStatFSResult* stats = [[FSStatFSResult alloc] initWithFileSystemTypeName:@"strata"];
    stats.blockSize       = 4096;
    stats.ioSize          = 256 * 1024;
    Message space{.op_ = Operation::SPACE};
    if (!client_.Call(space)) {
        stats.totalBytes = space.other_;
        stats.freeBytes = stats.availableBytes = std::min<std::uint64_t>(space.size_, space.other_);
        stats.usedBytes                        = stats.totalBytes - stats.freeBytes;
        stats.totalBlocks                      = stats.totalBytes / stats.blockSize;
        stats.availableBlocks = stats.freeBlocks = stats.freeBytes / stats.blockSize;
        stats.usedBlocks                         = stats.totalBlocks - stats.freeBlocks;
        stats.totalFiles                         = space.expected_;
        stats.freeFiles                          = space.offset_;
    }
    return stats;
}

/**
 * @brief Return the verified root object.
 * @param options Activation flags.
 * @param reply Root item callback.
 */
- (void)activateWithOptions:(FSTaskOptions*)options
               replyHandler:(void (^)(FSItem*, NSError*))reply {
    reply(nodes_[@(Message::root_)], nil);
}

/**
 * @brief Accept a mount after the host has validated the resource.
 * @param options Mount flags.
 * @param reply Completion callback.
 */
- (void)mountWithOptions:(FSTaskOptions*)options replyHandler:(void (^)(NSError*))reply {
    reply(nil);
}

/**
 * @brief Acknowledge loss of kernel visibility. Deactivation handles synchronization.
 * @param reply Completion callback.
 */
- (void)unmountWithReplyHandler:(void (^)(void))reply {
    reply();
}

/**
 * @brief Flush the shared engine before releasing the volume.
 * @param options Deactivation flags.
 * @param reply Completion with any delayed write error.
 */
- (void)deactivateWithOptions:(FSDeactivateOptions)options replyHandler:(void (^)(NSError*))reply {
    [self synchronizeWithFlags:FSSyncFlagsWait replyHandler:reply];
}

/**
 * @brief Never acknowledge a requested flush before the engine's barrier returns.
 * @param flags Sync policy from the kernel.
 * @param reply Completion callback.
 */
- (void)synchronizeWithFlags:(FSSyncFlags)flags replyHandler:(void (^)(NSError*))reply {
    Message request{.op_ = Operation::SYNC};
    reply(Failure(client_.Call(request)));
}

/**
 * @brief Fetch current attributes including open, unlinked files.
 * @param desiredAttributes Requested fields.
 * @param item Active FSKit identity.
 * @param reply Receives supported attributes.
 */
- (void)getAttributes:(FSItemGetAttributesRequest*)desiredAttributes
               ofItem:(FSItem*)item
         replyHandler:(void (^)(FSItemAttributes*, NSError*))reply {
    Message   message{.op_ = Operation::STAT, .item_ = Key(item)};
    const int error = client_.Call(message);
    reply(error ? nil : Attributes(message), Failure(error));
}

/**
 * @brief Apply supported size and permission changes as one host operation.
 * @param newAttributes Requested edits and consumed-attribute mask.
 * @param item Active file or directory.
 * @param reply Receives the updated attributes.
 */
- (void)setAttributes:(FSItemSetAttributesRequest*)newAttributes
               onItem:(FSItem*)item
         replyHandler:(void (^)(FSItemAttributes*, NSError*))reply {
    Message message{.op_ = Operation::CHANGE, .item_ = Key(item)};
    if ([newAttributes isValid:FSItemAttributeFileID] ||
        [newAttributes isValid:FSItemAttributeParentID] ||
        [newAttributes isValid:FSItemAttributeType] ||
        [newAttributes isValid:FSItemAttributeLinkCount] ||
        [newAttributes isValid:FSItemAttributeAllocSize]) {
        reply(nil, Failure(EINVAL));
        return;
    }
    FSItemAttribute consumed = static_cast<FSItemAttribute>(0);
    if ([newAttributes isValid:FSItemAttributeMode]) {
        message.mode_ = newAttributes.mode & 0777;
        consumed |= FSItemAttributeMode;
    }
    if ([newAttributes isValid:FSItemAttributeSize] && !((NXRStrataItem*)item)->directory_) {
        if (newAttributes.size > INT64_MAX) {
            reply(nil, Failure(EFBIG));
            return;
        }
        message.size_ = newAttributes.size;
        consumed |= FSItemAttributeSize;
    }
    const int error = read_only_ ? EROFS : client_.Call(message);
    if (!error) {
        newAttributes.consumedAttributes = consumed;
    }
    reply(error ? nil : Attributes(message), Failure(error));
}

/**
 * @brief Resolve one direct child without caching mutable metadata.
 * @param name Raw name.
 * @param directory Parent identity.
 * @param reply Child item and exact name.
 */
- (void)lookupItemNamed:(FSFileName*)name
            inDirectory:(FSItem*)directory
           replyHandler:(void (^)(FSItem*, FSFileName*, NSError*))reply {
    Message        message{.op_ = Operation::LOOKUP, .item_ = Key(directory)};
    int            error = 0;
    NXRStrataItem* item  = nil;
    @synchronized(self) {
        error = client_.Call(message, Bytes(name));
        if (!error) {
            item = [self Bind:message];
        }
    }
    reply(item, error ? nil : name, Failure(error));
}

/**
 * @brief Release the native reference exactly once.
 * @param item Inactive object.
 * @param reply Completion including any close error.
 */
- (void)reclaimItem:(FSItem*)item replyHandler:(void (^)(NSError*))reply {
    Message message{.op_ = Operation::RECLAIM, .item_ = Key(item)};
    int     error = 0;
    @synchronized(self) {
        if (message.item_ != Message::root_ && nodes_[@(message.item_)] == item) {
            [nodes_ removeObjectForKey:@(message.item_)];
            error = client_.Call(message);
        }
    }
    reply(Failure(error));
}

/**
 * @brief Create only regular files and directories, preserving root isolation.
 * @param name New direct child.
 * @param type Requested file type.
 * @param directory Parent item.
 * @param newAttributes Creation mode.
 * @param reply New identity and name.
 */
- (void)createItemNamed:(FSFileName*)name
                   type:(FSItemType)type
            inDirectory:(FSItem*)directory
             attributes:(FSItemSetAttributesRequest*)newAttributes
           replyHandler:(void (^)(FSItem*, FSFileName*, NSError*))reply {
    if (type != FSItemTypeFile && type != FSItemTypeDirectory) {
        reply(nil, nil, Failure(ENOTSUP));
        return;
    }
    Message    message{.op_ = Operation::CREATE, .item_ = Key(directory)};
    const BOOL mode      = [newAttributes isValid:FSItemAttributeMode];
    message.flags_       = type == FSItemTypeDirectory;
    message.mode_        = mode ? newAttributes.mode & 0777 : (message.flags_ ? 0755 : 0644);
    int            error = 0;
    NXRStrataItem* item  = nil;
    @synchronized(self) {
        error = read_only_ ? EROFS : client_.Call(message, Bytes(name));
        if (!error) {
            item = [self Bind:message];
            if (mode) {
                newAttributes.consumedAttributes = FSItemAttributeMode;
            }
        }
    }
    reply(item, error ? nil : name, Failure(error));
}

/**
 * @brief Remove only the name matching the supplied identity.
 * @param item Object to unlink.
 * @param name Basename.
 * @param directory Parent identity.
 * @param reply Completion callback.
 */
- (void)removeItem:(FSItem*)item
             named:(FSFileName*)name
     fromDirectory:(FSItem*)directory
      replyHandler:(void (^)(NSError*))reply {
    Message message{.op_ = Operation::REMOVE, .item_ = Key(item), .parent_ = Key(directory)};
    reply(Failure(read_only_ ? EROFS : client_.Call(message, Bytes(name))));
}

/**
 * @brief Perform a single atomic rename including a checked replacement.
 * @param item Source object.
 * @param sourceDirectory Original parent.
 * @param sourceName Original name.
 * @param destinationName Final name.
 * @param destinationDirectory Final parent.
 * @param overItem Optional object to replace.
 * @param reply New basename or an error.
 */
- (void)renameItem:(FSItem*)item
       inDirectory:(FSItem*)sourceDirectory
             named:(FSFileName*)sourceName
         toNewName:(FSFileName*)destinationName
       inDirectory:(FSItem*)destinationDirectory
          overItem:(FSItem*)overItem
      replyHandler:(void (^)(FSFileName*, NSError*))reply {
    Message message{
        .op_       = Operation::RENAME,
        .item_     = Key(item),
        .parent_   = Key(sourceDirectory),
        .other_    = Key(destinationDirectory),
        .expected_ = Key(overItem)};
    std::string names(Bytes(sourceName));
    names.push_back('\0');
    names.append(Bytes(destinationName));
    const int error = read_only_ ? EROFS : client_.Call(message, names);
    reply(error ? nil : destinationName, Failure(error));
}

/**
 * @brief Return a bounded directory page, honoring the packer's resume cookie.
 * @param directory Parent item.
 * @param cookie Next record or the initial cookie.
 * @param verifier Previous directory verifier.
 * @param attributes Optional attribute request.
 * @param packer Framework-owned output buffer.
 * @param reply New verifier or an invalid-cookie error.
 */
- (void)enumerateDirectory:(FSItem*)directory
          startingAtCookie:(FSDirectoryCookie)cookie
                  verifier:(FSDirectoryVerifier)verifier
       providingAttributes:(FSItemGetAttributesRequest*)attributes
               usingPacker:(FSDirectoryEntryPacker*)packer
              replyHandler:(void (^)(FSDirectoryVerifier, NSError*))reply {
    const std::uint64_t dots  = attributes ? 0 : 2;
    const auto          first = cookie > dots ? cookie - dots : 0;
    Message             message{
        .op_       = Operation::LIST,
        .item_     = Key(directory),
        .expected_ = verifier,
        .offset_   = static_cast<std::int64_t>(first)};
    std::string page(Message::limit_, '\0');
    const int   error = client_.Call(message, {}, page.data(), page.size());
    if (error) {
        reply(verifier, Failure(error == ESTALE ? FSErrorInvalidDirectoryCookie : error));
        return;
    }
    for (auto i = cookie; i < dots; ++i) {
        const auto id = i && message.item_ != Message::root_ ? message.parent_ : message.item_;
        if (![packer packEntryWithName:[FSFileName nameWithString:i ? @".." : @"."]
                              itemType:FSItemTypeDirectory
                                itemID:static_cast<FSItemID>(id)
                            nextCookie:i + 1
                            attributes:nil]) {
            reply(message.expected_, nil);
            return;
        }
    }
    std::string_view remaining(page.data(), message.length_);
    while (!remaining.empty()) {
        Message entry;
        if (remaining.size() < sizeof(entry)) {
            reply(verifier, Failure(EIO));
            return;
        }
        std::memcpy(&entry, remaining.data(), sizeof(entry));
        remaining.remove_prefix(sizeof(entry));
        if (!entry.length_ || entry.length_ > remaining.size() ||
            entry.offset_ <= message.offset_) {
            reply(verifier, Failure(EIO));
            return;
        }
        FSFileName* name = [FSFileName nameWithBytes:remaining.data() length:entry.length_];
        remaining.remove_prefix(entry.length_);
        if (![packer packEntryWithName:name
                              itemType:S_ISDIR(entry.mode_) ? FSItemTypeDirectory : FSItemTypeFile
                                itemID:static_cast<FSItemID>(entry.item_)
                            nextCookie:entry.offset_ + dots
                            attributes:attributes ? Attributes(entry) : nil]) {
            break;
        }
    }
    reply(message.expected_, nil);
}

/**
 * @brief Keep one file description across positional I/O.
 * @param item File or directory to open.
 * @param modes Requested access.
 * @param reply Completion callback.
 */
- (void)openItem:(FSItem*)item
       withModes:(FSVolumeOpenModes)modes
    replyHandler:(void (^)(NSError*))reply {
    Message message{.op_ = Operation::OPEN, .item_ = Key(item)};
    if (read_only_ && (modes & FSVolumeOpenModesWrite)) {
        reply(Failure(EROFS));
        return;
    }
    reply(((NXRStrataItem*)item)->directory_ ? nil : Failure(client_.Call(message)));
}

/**
 * @brief Preserve a shared handle until all open modes have been released.
 * @param item Closing item.
 * @param modes Modes still active.
 * @param reply Completion including delayed write failures.
 */
- (void)closeItem:(FSItem*)item
     keepingModes:(FSVolumeOpenModes)modes
     replyHandler:(void (^)(NSError*))reply {
    Message message{.op_ = Operation::CLOSE, .item_ = Key(item)};
    reply(modes || ((NXRStrataItem*)item)->directory_ ? nil : Failure(client_.Call(message)));
}

/**
 * @brief Fill the framework's destination buffer directly.
 * @param item Open file.
 * @param offset First byte.
 * @param length Requested byte count.
 * @param buffer Borrowed kernel-facing storage.
 * @param reply Completed count and error.
 */
- (void)readFromFile:(FSItem*)item
              offset:(off_t)offset
              length:(size_t)length
          intoBuffer:(FSMutableFileDataBuffer*)buffer
        replyHandler:(void (^)(size_t, NSError*))reply {
    std::size_t total = 0;
    const int   error = length > buffer.length ? EINVAL
                                               : Transfer(
                                                     client_,
                                                     item,
                                                     offset,
                                                     length,
                                                     nullptr,
                                                     static_cast<char*>(buffer.mutableBytes),
                                                     total);
    reply(total, Failure(error));
}

/**
 * @brief Send the borrowed data in bounded frames without a second file copy.
 * @param contents Source bytes.
 * @param item Open destination.
 * @param offset First byte.
 * @param reply Completed count and error.
 */
- (void)writeContents:(NSData*)contents
               toFile:(FSItem*)item
             atOffset:(off_t)offset
         replyHandler:(void (^)(size_t, NSError*))reply {
    std::size_t total = 0;
    const int   error = read_only_ ? EROFS
                                   : Transfer(
                                         client_,
                                         item,
                                         offset,
                                         contents.length,
                                         static_cast<const char*>(contents.bytes),
                                         nullptr,
                                         total);
    reply(total, Failure(error));
}

/**
 * @brief Reject unsupported symbolic-link reads.
 * @param item Candidate link.
 * @param reply Receives ENOTSUP.
 */
- (void)readSymbolicLink:(FSItem*)item replyHandler:(void (^)(FSFileName*, NSError*))reply {
    reply(nil, Failure(ENOTSUP));
}

/**
 * @brief Reject symbolic links without materializing the target as a file.
 * @param name Link name.
 * @param directory Parent item.
 * @param newAttributes Requested attributes.
 * @param contents Link target.
 * @param reply Receives ENOTSUP.
 */
- (void)createSymbolicLinkNamed:(FSFileName*)name
                    inDirectory:(FSItem*)directory
                     attributes:(FSItemSetAttributesRequest*)newAttributes
                   linkContents:(FSFileName*)contents
                   replyHandler:(void (^)(FSItem*, FSFileName*, NSError*))reply {
    reply(nil, nil, Failure(ENOTSUP));
}

/**
 * @brief Reject hard links since the engine has no shared-link namespace.
 * @param item Existing object.
 * @param name Additional name.
 * @param directory Parent item.
 * @param reply Receives ENOTSUP.
 */
- (void)createLinkToItem:(FSItem*)item
                   named:(FSFileName*)name
             inDirectory:(FSItem*)directory
            replyHandler:(void (^)(FSFileName*, NSError*))reply {
    reply(nil, Failure(ENOTSUP));
}

@end

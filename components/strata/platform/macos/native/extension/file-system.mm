/**
 * @file file-system.mm
 * @brief Load only host-issued Strata resources from the signed shared app group.
 */

#import "file-system.h"

#import "volume.h"
#include "../endpoint.h"

#include <cerrno>
#include <sys/socket.h>
#include <unistd.h>

namespace {

/**
 * @brief Accept only a canonical strata://UUID resource with no path or options.
 * @param resource Resource provided by FSKit.
 * @return Validated identifier or nil for unrelated resources.
 */
NSUUID* Token(FSResource* resource) {
    if (![resource isKindOfClass:FSGenericURLResource.class]) {
        return nil;
    }
    NSURL* url = ((FSGenericURLResource*)resource).url;
    if (!url.host.length || ![url.scheme.lowercaseString isEqualToString:@"strata"] || url.user ||
        url.password || url.port || url.query || url.fragment ||
        (url.path.length && ![url.path isEqualToString:@"/"])) {
        return nil;
    }
    return [[NSUUID alloc] initWithUUIDString:url.host];
}

/**
 * @brief Connect only to the group endpoint derived from a validated UUID.
 * @param uuid Per-mount identity.
 * @param volume Volume consuming the connected socket.
 * @param readOnly True when requested at resource load.
 * @return Zero or a positive POSIX error.
 */
int Connect(NSUUID* uuid, NXRStrataVolume* volume, BOOL readOnly) {
    sockaddr_un address{};
    if (const int error = XOS::Strata::Platform::Native::Address(uuid, address)) {
        return error;
    }
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return errno;
    }
    if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        const int error = errno;
        close(fd);
        return error;
    }
    return [volume Attach:fd readOnly:readOnly];
}

}

@implementation NXRStrataFileSystem {
    /**
     * @brief Retain the volume until FSKit finishes unloading the resource.
     */
    NXRStrataVolume* volume_;
}

/**
 * @brief Recognize only the app's generic URL scheme.
 * @param resource Candidate FSKit resource.
 * @param reply Receives the session-scoped container identifier or a negative match.
 */
- (void)probeResource:(FSResource*)resource replyHandler:(void (^)(FSProbeResult*, NSError*))reply {
    NSUUID* uuid = Token(resource);
    if (!uuid) {
        reply(FSProbeResult.notRecognizedProbeResult, nil);
        return;
    }
    FSContainerIdentifier* identifier = [[FSContainerIdentifier alloc] initWithUUID:uuid];
    reply([FSProbeResult usableProbeResultWithName:@"Strata" containerID:identifier], nil);
}

/**
 * @brief Attach a native volume without opening any physical storage here.
 * @param resource Resource created by the mount helper.
 * @param options Load-time flags including read-only mode.
 * @param reply Receives the connected volume or a POSIX error.
 */
- (void)loadResource:(FSResource*)resource
             options:(FSTaskOptions*)options
        replyHandler:(void (^)(FSVolume*, NSError*))reply {
    NSUUID* uuid = Token(resource);
    if (!uuid || volume_) {
        reply(
            nil,
            [NSError errorWithDomain:NSPOSIXErrorDomain code:uuid ? EBUSY : EINVAL userInfo:nil]);
        return;
    }
    FSVolumeIdentifier* identifier = [[FSVolumeIdentifier alloc] initWithUUID:uuid];
    NXRStrataVolume*    volume =
        [[NXRStrataVolume alloc] initWithVolumeID:identifier
                                       volumeName:[FSFileName nameWithString:@"Strata"]];
    const BOOL readOnly = [options.taskOptions containsObject:@"--rdonly"] ||
                          [options.taskOptions containsObject:@"-r"];
    if (const int error = Connect(uuid, volume, readOnly)) {
        reply(nil, [NSError errorWithDomain:NSPOSIXErrorDomain code:error userInfo:nil]);
        return;
    }
    volume_              = volume;
    self.containerStatus = FSContainerStatus.ready;
    reply(volume, nil);
}

/**
 * @brief Release the connection after deactivation.
 * @param resource Resource being unloaded.
 * @param options Unload options supplied by FSKit.
 * @param reply Completion invoked after releasing the retained volume.
 */
- (void)unloadResource:(FSResource*)resource
               options:(FSTaskOptions*)options
          replyHandler:(void (^)(NSError*))reply {
    volume_ = nil;
    reply(nil);
}

@end

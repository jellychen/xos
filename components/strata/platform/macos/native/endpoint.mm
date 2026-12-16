/**
 * @file endpoint.mm
 * @brief Resolve the same sandbox-visible IPC endpoint in both processes.
 */

#include "endpoint.h"

#include <cerrno>
#include <cstring>

namespace XOS::Strata::Platform::Native {

/**
 * @brief Never use a path supplied by a mounted URL.
 * @param uuid Mount identity, not a file system name.
 * @param address Receives a path within the configured group container.
 * @return Zero or a positive POSIX error.
 */
int Address(NSUUID* uuid, sockaddr_un& address) {
    NSString* group = [NSBundle.mainBundle objectForInfoDictionaryKey:@"StrataAppGroup"];
    if (!uuid || ![group isKindOfClass:NSString.class] || !group.length) {
        return ENOTSUP;
    }
    NSURL* directory =
        [NSFileManager.defaultManager containerURLForSecurityApplicationGroupIdentifier:group];
    if (!directory) {
        return EACCES;
    }

    /*
     * Compact the UUID to keep long home-directory names within sun_path.
     */
    uuid_t bytes;
    [uuid getUUIDBytes:bytes];
    NSString* name = [[NSData dataWithBytes:bytes
                                     length:sizeof(bytes)] base64EncodedStringWithOptions:0];
    name = [[name substringToIndex:22] stringByReplacingOccurrencesOfString:@"/" withString:@"_"];
    NSURL* path        = [directory URLByAppendingPathComponent:name isDirectory:NO];
    address            = {};
    address.sun_len    = sizeof(address);
    address.sun_family = AF_UNIX;
    return [path getFileSystemRepresentation:address.sun_path maxLength:sizeof(address.sun_path)]
               ? 0
               : ENAMETOOLONG;
}

}

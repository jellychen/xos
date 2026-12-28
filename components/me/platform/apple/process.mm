/**
 * @file process.mm
 * @brief Reads the current Apple task and manages its Foundation process name.
 */

#include "../../native.h"

#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <unistd.h>

#import <Foundation/Foundation.h>
#import <TargetConditionals.h>

#if TARGET_OS_OSX
#include <libproc.h>
#import <Security/SecTask.h>
#else
#include <os/proc.h>
#endif

namespace XOS::Me {

/**
 * @brief Reads the runtime process name or executable basename.
 * @return Owned name, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetProcessName() {
    @autoreleasepool {
        /*
         * Copy the borrowed UTF-8 bytes before draining the pool.
         */
        const char* name = NSProcessInfo.processInfo.processName.UTF8String;
        if (!name || !*name) {
            return std::nullopt;
        }
        return std::string(name);
    }
}

/**
 * @brief Changes the process label where supported, leaving the image path intact.
 * @param name Borrowed nonempty name without NUL, at most 15 bytes on Linux.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetProcessName(std::string_view name) {
    /*
     * Foundation copies the label. Reject invalid UTF-8 before replacing the old value.
     */
    if (name.empty() || name.find('\0') != name.npos) {
        return false;
    }
    @autoreleasepool {
        /*
         * ARC releases the temporary label after the property has taken its copy.
         */
        NSString* label = [[NSString alloc] initWithBytes:name.data()
                                                   length:name.size()
                                                 encoding:NSUTF8StringEncoding];
        if (!label) {
            return false;
        }
        NSProcessInfo.processInfo.processName = label;
        return true;
    }
}

/**
 * @brief Queries the program image independently of its mutable name.
 * @return Owned native image path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetExecutablePath() {
    /*
     * dyld includes the trailing NUL in its required byte count.
     */
    std::uint32_t size = 0;
    if (_NSGetExecutablePath(nullptr, &size) != -1 || size < 2) {
        return std::nullopt;
    }

    /*
     * The returned image path may contain symlinks.
     */
    std::string path(size, '\0');
    if (_NSGetExecutablePath(path.data(), &size) != 0) {
        return std::nullopt;
    }
    path.resize(size - 1);
    return path;
}

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    @autoreleasepool {
        /*
         * Each Foundation argument is copied while the ARC-owned array is alive.
         */
        NSArray<NSString*>* arguments = NSProcessInfo.processInfo.arguments;
        Arguments           result;
        result.reserve(arguments.count);
        for (NSString* argument in arguments) {
            /*
             * A conversion failure would lose argument positions in a partial result.
             */
            const char* text = argument.UTF8String;
            if (!text) {
                return std::nullopt;
            }
            result.emplace_back(text);
        }
        return result;
    }
}

/**
 * @brief Reads the process creation time.
 * @return Wall clock creation timestamp, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> GetStartTime() {
    /*
     * Limit the kernel query to this process and require the complete native record.
     */
    int         selector[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
    kinfo_proc  process{};
    std::size_t size = sizeof(process);
    if (sysctl(selector, 4, &process, &size, nullptr, 0) != 0 || size != sizeof(process)) {
        return std::nullopt;
    }

    /*
     * The kernel stores the wall timestamp as Unix seconds plus microseconds.
     */
    const auto& start = process.kp_proc.p_starttime;
    if (start.tv_sec <= 0) {
        return std::nullopt;
    }
    return std::chrono::system_clock::from_time_t(start.tv_sec) +
           std::chrono::microseconds(start.tv_usec);
}

/**
 * @brief Inspects observable sandbox and container restrictions.
 * @return An owned snapshot with unavailable policy fields left empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Restrictions GetRestrictions() {
    /*
     * Desktop apps can inspect the sandbox entitlement. Mobile apps can query
     * their remaining dirty memory budget without linked private APIs.
     */
    Restrictions result;
#if TARGET_OS_OSX
    /*
     * Transfer both owned Core Foundation results to ARC for scoped release.
     */
    @autoreleasepool {
        id task = CFBridgingRelease(SecTaskCreateFromSelf(nullptr));
        if (task) {
            /*
             * An entitlement lookup error leaves the sandbox state unknown.
             */
            CFErrorRef error = nullptr;
            id         value = CFBridgingRelease(SecTaskCopyValueForEntitlement(
                (__bridge SecTaskRef)task, CFSTR("com.apple.security.app-sandbox"), &error));
            if (error) {
                CFRelease(error);
            } else {
                result.sandboxed_ = [value isEqual:@YES];
            }
        }
    }
#else
    if (@available(iOS 13.0, tvOS 13.0, watchOS 6.0, *)) {
        /*
         * Zero is ambiguous for hosts without an application memory budget.
         */
        if (const auto bytes = os_proc_available_memory()) {
            result.available_memory_bytes_ = bytes;
        }
    }
#endif
    return result;
}

namespace Detail {

/**
 * @brief Collects current resident, peak and virtual memory where available.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadMemory(ResourceUsage& usage) {
    /*
     * Only the original VM record prefix is required for these three counters.
     */
    task_vm_info_data_t    memory{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&memory), &count) ==
            KERN_SUCCESS &&
        count >= TASK_VM_INFO_REV0_COUNT) {
        usage.resident_memory_bytes_      = memory.resident_size;
        usage.peak_resident_memory_bytes_ = memory.resident_size_peak;
        usage.virtual_memory_bytes_       = memory.virtual_size;
    }
}

/**
 * @brief Adds platform thread, handle and storage counters.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadCounters(ResourceUsage& usage) {
    usage.descriptor_count_ = ReadDescriptorCount();
#if TARGET_OS_OSX
    /*
     * Storage byte counters are available through the desktop libproc API.
     */
    rusage_info_v2 io{};
    if (proc_pid_rusage(getpid(), RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t*>(&io)) == 0) {
        usage.read_bytes_    = io.ri_diskio_bytesread;
        usage.written_bytes_ = io.ri_diskio_byteswritten;
    }
#endif

    /*
     * Mach transfers one send right per thread and a VM allocation for the array.
     * Release both before returning the count, even if a thread has since exited.
     */
    thread_act_array_t     threads = nullptr;
    mach_msg_type_number_t count   = 0;
    if (task_threads(mach_task_self(), &threads, &count) == KERN_SUCCESS) {
        usage.thread_count_ = count;
        for (mach_msg_type_number_t index = 0; index < count; ++index) {
            mach_port_deallocate(mach_task_self(), threads[index]);
        }
        vm_deallocate(
            mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(*threads));
    }
}

}  // namespace Detail

}  // namespace XOS::Me

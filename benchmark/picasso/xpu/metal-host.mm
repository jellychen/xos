/**
 * @file metal-host.mm
 * @brief Metal device and queue reuse regression.
 */

#include "pixel-tests.h"
#include "../../../components/picasso/xpu/picasso-xpu.h"

#import <Metal/Metal.h>

/**
 * @brief Run one submission on a retained host command queue.
 * @return Nonzero on wrong pixels or lost host resources.
 */
int main() {
    using namespace XOS::Picasso::Xpu;

    @autoreleasepool {
        /*
         * ARC host references must survive canvas teardown.
         */
        auto        gpu   = MTLCreateSystemDefaultDevice();
        auto        queue = [gpu newCommandQueue];
        HostContext host{Backend::METAL, nullptr, (__bridge void*)gpu, (__bridge void*)queue};
        {
            Canvas canvas(15, 19, host);
            canvas.Clear(0xff123456);
            if (canvas.Readback()->Row(18)[14] != 0xff123456) {
                return 1;
            }
        }
        XOS::Picasso::Benchmark::CheckDevice(host);
        auto command = [queue commandBuffer];
        [command commit];
        [command waitUntilCompleted];
        return command.status == MTLCommandBufferStatusCompleted ? 0 : 1;
    }
}

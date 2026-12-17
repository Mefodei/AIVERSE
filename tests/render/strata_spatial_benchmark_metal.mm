#include "engine/gfx/Gfx.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

namespace aiverse::platform {
bool readContentFile(const std::string&,std::string& out){out.clear();return false;}
}
int runStrataSpatialBenchmark(aiverse::gfx::Device&);
int main() {
    @autoreleasepool {
        setenv("AIVERSE_METAL_CPU_MDI","1",1);
        auto layer=[CAMetalLayer layer];
        layer.device=MTLCreateSystemDefaultDevice();
        if (!layer.device) return 1;
        layer.drawableSize=CGSizeMake(8,8);
        auto d=aiverse::gfx::createMetalDevice((__bridge void*)layer);
        if (!d) return 1;
        return runStrataSpatialBenchmark(*d);
    }
}

#include <unistd.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
int main(void) {
 @autoreleasepool {
    alarm(25);
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    if (!gpu) return 1;
    printf("%s\n", gpu.name.UTF8String);
    if (![gpu.name containsString:@"Intel"])return 2;
    NSError *error=nil;
    id<MTLLibrary> lib=[gpu newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\nkernel void check(device uint* x [[buffer(0)]],uint i [[thread_position_in_grid]]) { x[i]=x[i]*3u+(i^23u); }" options:nil error:&error];
    if(!lib) {NSLog(@"%@",error);return 3;}
    id<MTLComputePipelineState> pipeline=[gpu newComputePipelineStateWithFunction:[lib newFunctionWithName:@"check"] error:&error];
    if(!pipeline) {NSLog(@"%@",error);return 4;}
    id<MTLCommandQueue> queue=[gpu newCommandQueue];
    id<MTLBuffer> buf=[gpu newBufferWithLength:4096 options:MTLResourceStorageModeShared];
    if(!buf || !queue)return 5;
    uint32_t *values=[buf contents];
    for(uint32_t r=0;r<3;++r){
       for(uint32_t i=0;i<1024;++i)values[i]=i+17*r;
       id<MTLCommandBuffer> cb=[queue commandBuffer];
       id<MTLComputeCommandEncoder> enc=[cb computeCommandEncoder];
       [enc setComputePipelineState:pipeline];[enc setBuffer:buf offset:0 atIndex:0];
       [enc dispatchThreadgroups:MTLSizeMake(32,1,1) threadsPerThreadgroup:MTLSizeMake(32,1,1)];
       [enc endEncoding];[cb commit];[cb waitUntilCompleted];
       if(cb.status!=MTLCommandBufferStatusCompleted)return 6;
       for(uint32_t i=0;i<1024;++i)if(values[i]!=(i+17*r)*3+(i^23))return 7;
       printf("PASS Metal %u/3 1024 values\n",r+1);
    }
    return 0;
 }
}

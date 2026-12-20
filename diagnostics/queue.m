#include <unistd.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
int main(void) {
 @autoreleasepool {
    alarm(25);
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    if (!gpu || ![gpu.name containsString:@"Intel"])return 1;
    id<MTLCommandQueue> queue=[gpu newCommandQueue];
    enum { length=1024*1024, count=32, depth=4 };
    id<MTLBuffer> input[depth],output[depth],scratch[depth];
    id<MTLCommandBuffer> pending[depth];
    for(unsigned k=0;k<depth;++k){
      input[k]=[gpu newBufferWithLength:length options:MTLResourceStorageModeShared];
      output[k]=[gpu newBufferWithLength:length options:MTLResourceStorageModeShared];
      scratch[k]=[gpu newBufferWithLength:length options:MTLResourceStorageModePrivate];
      if(!queue||!input[k]||!output[k]||!scratch[k])return 2;
    }
    for(unsigned base=0;base<count;base+=depth) {
      for(unsigned k=0;k<depth;++k){
        uint32_t *src=input[k].contents;
        for(uint32_t i=0;i<length/4;++i)src[i]=((i+1)*0x9E3779B1u)^(base+k+13);
        memset(output[k].contents,0xAA,length);
        id<MTLCommandBuffer> cb=[queue commandBuffer];
        id<MTLBlitCommandEncoder> blit=[cb blitCommandEncoder];
        if(!blit)return 3;
        [blit copyFromBuffer:input[k] sourceOffset:0 toBuffer:scratch[k] destinationOffset:0 size:length];
        [blit copyFromBuffer:scratch[k] sourceOffset:0 toBuffer:output[k] destinationOffset:0 size:length];
        [blit endEncoding];pending[k]=cb;[cb commit];
      }
      for(unsigned k=0;k<depth;++k){
        [pending[k] waitUntilCompleted];
        if(pending[k].status!=MTLCommandBufferStatusCompleted){NSLog(@"%@",pending[k].error);return 4;}
        if(memcmp(input[k].contents,output[k].contents,length)){fprintf(stderr,"frame %u mismatch\n",base+k);return 5;}
      }
    }
    printf("PASS %s, %d paired copies, %d in flight, %d MiB read back exactly\n",gpu.name.UTF8String,count,depth,count);
    return 0;
 }
}

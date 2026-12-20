#include <unistd.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <unistd.h>
int main(void) {
 @autoreleasepool {
    alarm(25);
  id<MTLDevice> dev=MTLCreateSystemDefaultDevice();
  if (!dev || ![dev.name containsString:@"Intel"]) return 1;
  NSError *err=nil;
  NSString *source=@"#include <metal_stdlib>\nusing namespace metal;\n"
    @"vertex float4 vtx(uint i [[vertex_id]]){float2 p[3]={float2(-1,-1),float2(3,-1),float2(-1,3)};return float4(p[i],0,1);}\n"
    @"fragment float4 pixel(float4 p [[position]],constant uint &k [[buffer(0)]]){uint x=uint(p.x);uint y=uint(p.y);return float4(float((x>>4^y>>4^k)&1u),float((x>>5^k>>1)&1u),float((y>>3^k>>2)&1u),1.0);}";
  id<MTLLibrary> lib=[dev newLibraryWithSource:source options:nil error:&err];
  if(!lib){NSLog(@"%@",err);return 2;}
  MTLRenderPipelineDescriptor *desc=[MTLRenderPipelineDescriptor new];
  desc.vertexFunction=[lib newFunctionWithName:@"vtx"];
  desc.fragmentFunction=[lib newFunctionWithName:@"pixel"];
  desc.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA8Unorm;
  id<MTLRenderPipelineState> pipeline=[dev newRenderPipelineStateWithDescriptor:desc error:&err];
  if(!pipeline){NSLog(@"%@",err);return 3;}
  enum{W=256,H=160};
  MTLTextureDescriptor *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:W height:H mipmapped:NO];
  td.usage=MTLTextureUsageRenderTarget;td.storageMode=MTLStorageModePrivate;
  id<MTLTexture> tex=[dev newTextureWithDescriptor:td];
  id<MTLBuffer> buf=[dev newBufferWithLength:4*W*H options:MTLResourceStorageModeShared];
  id<MTLCommandQueue> q=[dev newCommandQueue];
  if(!tex||!buf||!q)return 4;
  for (uint32_t i=0;i<8;i++) {
   MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
   pass.colorAttachments[0].texture=tex;pass.colorAttachments[0].loadAction=MTLLoadActionClear;
   pass.colorAttachments[0].clearColor=MTLClearColorMake(0.5,0.5,0.5,0);
   pass.colorAttachments[0].storeAction=MTLStoreActionStore;
   id<MTLCommandBuffer> cb=[q commandBuffer];
   id<MTLRenderCommandEncoder> enc=[cb renderCommandEncoderWithDescriptor:pass];
   [enc setRenderPipelineState:pipeline];[enc setFragmentBytes:&i length:sizeof(i) atIndex:0];
   [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];[enc endEncoding];
   id<MTLBlitCommandEncoder> copy=[cb blitCommandEncoder];
   [copy copyFromTexture:tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(W,H,1) toBuffer:buf destinationOffset:0 destinationBytesPerRow:4*W destinationBytesPerImage:4*W*H];
   [copy endEncoding];[cb commit];[cb waitUntilCompleted];
   if(cb.status!=MTLCommandBufferStatusCompleted){NSLog(@"%@",cb.error);return 5;}
   uint8_t *b=buf.contents; unsigned errors=0;
   for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++){
     uint8_t *c=b+4*(W*y+x);
     if(c[0]!=255*((x/16+y/16+i)%2)||c[1]!=255*((x/32+i/2)%2)||c[2]!=255*((y/8+i/4)%2)||c[3]!=255) ++errors;
   }
   printf("frame %u of 8, mismatched pixels %u of %u\n",i+1,errors,W*H);fflush(stdout);
   if(errors)return 6;
   usleep(25000);
  }
 }
 return 0;
}

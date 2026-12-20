#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#include <cpuid.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static bool hardware(void) {
    unsigned raw[12]={},a,b,c,d;
    for(unsigned i=0;i<3;i++) __cpuid(0x80000002u+i,raw[4*i],raw[4*i+1],raw[4*i+2],raw[4*i+3]);
    __cpuid(1,a,b,c,d);
    unsigned sig=a;
    __cpuid_count(7,0,a,b,c,d);
    if (sig!=0x906a3 || !(d&(1u<<15)) || !memmem(raw,sizeof raw,"i9-12900H",9)) return false;
    io_iterator_t it;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("IOPCIDevice"),&it)) return false;
    bool gpu=false;
    io_service_t s;
    while ((s=IOIteratorNext(it))) {
        NSData *vid=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR("vendor-id"),0,0));
        NSData *did=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR("device-id"),0,0));
        if (vid.length==4 && did.length==4 && *(const uint32_t *)vid.bytes==0x8086 && *(const uint32_t *)did.bytes==0x46a6) gpu=true;
        IOObjectRelease(s);
    }
    IOObjectRelease(it);
    if(gpu) puts("i9-12900H + Intel Iris Xe 46A6");
    return gpu;
}
static bool power(void) {
    io_iterator_t it;
    if(IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("AppleIntelFramebuffer"),&it)) return false;
    io_service_t s; int n=0,up=0;
    while((s=IOIteratorNext(it))) {
        NSDictionary *pm=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR("IOPowerManagement"),0,0));
        n++;
        if([pm[@"CurrentPowerState"] intValue]==2) up++;
        IOObjectRelease(s);
    }
    IOObjectRelease(it);
    fprintf(stderr,"显示通道就绪 %d/%d\n",up,n);
    return n && up==n;
}
static bool state(void) {
    io_registry_entry_t reg=IORegistryGetRootEntry(kIOMainPortDefault);
    CFMutableDictionaryRef raw=0;
    kern_return_t rc=IORegistryEntryCreateCFProperties(reg,&raw,0,0);
    IOObjectRelease(reg);
    if(rc || !raw) return false;
    NSDictionary *p=CFBridgingRelease(raw);
    for (NSString *key in @[@"TGLSchedulerPushWaitReady",@"TGLBlitCopyReplayReady",@"TGLAcceleratorAdmissionReady",
         @"TGLCSB12Routed",@"TGLCSB12ModePatched",@"TGLS0SleepHookRouted",
         @"TGLHostObservationRouted",@"TGLHangWakeFixReady",@"TGLGpuRecReady",@"TGLStampFixReady",@"N97FBLifecycleHooksReady",
         @"N97FBClockSetHookReady",@"WEXDisplay13PagingContractReady",@"TGLBlitAdmissionReady"]) {
        if(![p[key] isEqual:@YES]) {fprintf(stderr,"未就绪 %s\n",key.UTF8String);return false;}
    }
    NSData *csb=p[@"TGLCSB12Live"],*blt=p[@"TGLBlitAdmissionLive"],*rec=p[@"TGLGpuRecLive"];
    if(csb.length!=480 || blt.length!=48 || rec.length<12 || p[@"N97FBFirstResourceFault"] || !p[@"TGLCSBElementPairs"])return false;
    uint64_t r[10],b[6]; uint32_t g[3];
    memcpy(r,csb.bytes,sizeof r);memcpy(b,blt.bytes,sizeof b);memcpy(g,rec.bytes,sizeof g);
    if (r[2] || r[9]!=1 || !power()) return false;
    printf("%llu %llu %llu %llu %u\n",r[3],b[0],b[1],b[4],g[2]);
    return true;
}
int main(int argc,const char **argv) {
    @autoreleasepool {
        if(argc!=2)return 2;
        if(!strcmp(argv[1],"hardware"))return !hardware();
        if(!strcmp(argv[1],"state"))return !state();
        return 2;
    }
}

// CVDisplayLink measures the system callback cadence, not panel light output.
#include <CoreVideo/CoreVideo.h>
#include <CoreGraphics/CoreGraphics.h>
#include <unistd.h>
#include <stdatomic.h>
#include <stdio.h>
#include <math.h>
static atomic_int count;
static double stamps[512];

static CVReturn tick(CVDisplayLinkRef link, const CVTimeStamp *now,
                     const CVTimeStamp *out, CVOptionFlags flags,
                     CVOptionFlags *result, void *ptr) {
    int i = atomic_load(&count);
    if (i < 512 && out->videoTimeScale > 0) {
        stamps[i] = (double)out->videoTime / out->videoTimeScale;
        atomic_store(&count, i+1);
    }
    return kCVReturnSuccess;
}

int main(void) {
    alarm(10);
    CGDirectDisplayID d = CGMainDisplayID();
    if (!CGDisplayIsBuiltin(d)) {
        fputs("请把内屏设为主屏后再测。\n", stderr);
        return 1;
    }
    CGDisplayModeRef mode = CGDisplayCopyDisplayMode(d);
    if (!mode) return 1;
    size_t w = CGDisplayModeGetPixelWidth(mode);
    size_t h = CGDisplayModeGetPixelHeight(mode);
    double hz = CGDisplayModeGetRefreshRate(mode);
    printf("内屏逻辑 %zu×%zu，渲染 %zu×%zu，模式 %.2f Hz\n",
           CGDisplayModeGetWidth(mode), CGDisplayModeGetHeight(mode),w,h,hz);
    CGDisplayModeRelease(mode);
    if (w != 2560 || h != 1600 || (fabs(hz-60)>1 && fabs(hz-120)>1)) {
        fputs("不属于固定刷新率 2560×1600 @ 60/120 Hz 基准。\n", stderr);
        return 2;
    }
    CVDisplayLinkRef link = NULL;
    if (CVDisplayLinkCreateWithCGDisplay(d,&link)) return 3;
    if (CVDisplayLinkSetOutputCallback(link,tick,NULL) || CVDisplayLinkStart(link)) {
        CVDisplayLinkRelease(link);
        return 3;
    }
    sleep(2);
    CVDisplayLinkStop(link);
    CVDisplayLinkRelease(link);
    int n = atomic_load(&count);
    if (n < 10 || stamps[n-1] <= stamps[0]) return 4;
    double gap = 0;
    for (int i=1; i<n; ++i) {
        if (stamps[i]<=stamps[i-1]) return 4;
        gap = fmax(gap, (stamps[i]-stamps[i-1])*1000.0);
    }
    double measured = (n-1)/(stamps[n-1]-stamps[0]);
    printf("回调 %d 次，%.2f Hz，最大间隔 %.2f ms\n", n,measured,gap);
    return fabs(measured-hz)<=2 && n>=hz*1.8 && gap<=3000.0/hz+0.1 ? 0 : 5;
}

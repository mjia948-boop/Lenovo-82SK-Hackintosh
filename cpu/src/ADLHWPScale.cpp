/*
 * Desktop-only Tahoe variant for the 82SK i9-12900H. The app verifies
 * OpenCore's emulation separately. Hardware identity here uses real CPUID.
 * No scaling until an administrator explicitly requests it after login.
 */

#include <Headers/plugin_start.hpp>
#include <Headers/kern_api.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>


#include <mach/mach_types.h>
#include <mach/kmod.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <stdint.h>
#include <string.h>
#include "guard.hpp"

extern "C" const char version[];

extern "C" {
    int snprintf(char *str, size_t size, const char *format, ...);
    void bzero(void *s, size_t n);

    kern_return_t ADDPR(kern_start)(kmod_info_t *ki, void *d);
    kern_return_t ADDPR(kern_stop)(kmod_info_t *ki, void *d);
}

SYSCTL_DECL(_debug);

#define HWP_MAX_CPUS 64
#define HWP_DUMP_BUFSZ 16384
#define HWP_STATS_BUFSZ 1024

struct hwp_cpu_sample {
    uint32_t valid;
    uint32_t apic_id;
    uint32_t core_type;      /* CPUID 0x1A EAX[31:24]: 0x40=P-core, 0x20=E-core */
    uint32_t max_leaf;
    uint32_t cpuid_06_eax;
    uint64_t msr_1ad;
    uint64_t msr_19c;
    uint64_t msr_1b1;
    uint64_t msr_770;
    uint64_t msr_771;
    uint64_t msr_772;
    uint64_t msr_774;
    uint8_t  hwp_supported;
    uint8_t  hwp_pkg_supported;
    uint8_t  pm_enabled;
    uint8_t  pkg_read;
};

struct hwp_probe_ctx {
    struct hwp_cpu_sample cpus[HWP_MAX_CPUS];
};

static struct hwp_probe_ctx g_ctx;
static char g_dump_buf[HWP_DUMP_BUFSZ];
static size_t g_dump_len = 0;
static int g_has_cached_dump = 0;
static volatile int g_probe_busy = 0;

static char g_stats_buf[HWP_STATS_BUFSZ];
static size_t g_stats_len = 0;
static int g_has_cached_stats = 0;
static volatile int g_stats_busy = 0;

/* Runtime scaling state */
using xcpm_set_pstate_fn = void (*)(uint32_t desired);
static mach_vm_address_t g_original = 0;
static volatile int g_route_ok = 0;
static volatile int g_enable = 0;

static uint8_t  g_core_type[HWP_MAX_CPUS];
static uint32_t g_pcore_highest = 0;
static uint32_t g_ecore_highest = 0;

static volatile uint64_t g_hook_calls = 0;
static volatile uint64_t g_writes_774 = 0;
static volatile uint64_t g_last_raw_msr = 0;
static volatile uint64_t g_last_scaled_msr = 0;

static inline void cpuid_leaf(uint32_t leaf, uint32_t subleaf,
                              uint32_t *eax, uint32_t *ebx,
                              uint32_t *ecx, uint32_t *edx) {
    __asm__ volatile("cpuid"
                     : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
                     : "a"(leaf), "c"(subleaf));
}

// XNU x86_64 mp.h, proc_reg.h and locore.s. Missing helpers fail closed.
// There is no direct RDMSR/WRMSR fallback in this driver.
static void (*mp_rendezvous_no_intrs)(void (*)(void *), void *);
static int (*cpu_number)();
static int (*interrupts_enabled)();
static volatile uint64_t g_context_skips = 0;
static const int *cpu_count;
static int (*try_read)(uint32_t, uint32_t *, uint32_t *);
static int (*try_write)(uint32_t, uint64_t);
static volatile uint64_t g_read_errors = 0, g_write_errors = 0;

static inline bool read_msr(uint32_t id, uint64_t &value) {
    uint32_t lo = 0, hi = 0;
    if (try_read(id, &lo, &hi) != 0) {
        __sync_fetch_and_add(&g_read_errors, 1);
        return false;
    }
    value = (static_cast<uint64_t>(hi) << 32) | lo;
    return true;
}

static inline uint32_t scale_adl_pcore(uint32_t ratio_100mhz, uint32_t cap_hi) {
    if (ratio_100mhz == 0) return 0;
    uint32_t scaled = (ratio_100mhz * 100000u + 78740u) / 78741u;
    if (cap_hi > 0 && scaled > cap_hi) scaled = cap_hi;
    if (scaled > 255u) scaled = 255u;
    return scaled;
}

static void probe_cpu_cb(void *arg) {
    struct hwp_probe_ctx *ctx = static_cast<struct hwp_probe_ctx *>(arg);
    int cpu = cpu_number();
    if (cpu < 0 || cpu >= HWP_MAX_CPUS) {
        return;
    }

    struct hwp_cpu_sample *s = &ctx->cpus[cpu];
    uint32_t eax = 0, ebx = 0, ecx = 0, edx = 0;

    cpuid_leaf(0, 0, &eax, &ebx, &ecx, &edx);
    s->max_leaf = eax;

    if (s->max_leaf >= 0x06) {
        cpuid_leaf(0x06, 0, &eax, &ebx, &ecx, &edx);
        s->cpuid_06_eax = eax;
        s->hwp_supported = (eax & (1u << 7)) ? 1 : 0;
        s->hwp_pkg_supported = (eax & (1u << 11)) ? 1 : 0;
    }

    if (s->max_leaf >= 0x0B) {
        cpuid_leaf(0x0B, 0, &eax, &ebx, &ecx, &edx);
        s->apic_id = edx;
    }

    if (s->max_leaf >= 0x1A) {
        cpuid_leaf(0x1A, 0, &eax, &ebx, &ecx, &edx);
        s->core_type = (eax >> 24) & 0xFFu;
    }

    if (!read_msr(0x1AD, s->msr_1ad)) return;

    if (s->cpuid_06_eax & (1u << 0)) {
        if (!read_msr(0x19C, s->msr_19c)) return;
    }
    if (s->cpuid_06_eax & (1u << 6)) {
        if (!read_msr(0x1B1, s->msr_1b1)) return;
    }

    if (s->hwp_supported) {
        if (!read_msr(0x770, s->msr_770)) return;
        s->pm_enabled = (s->msr_770 & 1ULL) ? 1 : 0;
        if (s->pm_enabled) {
            if (!read_msr(0x771, s->msr_771)) return;
            if (!read_msr(0x774, s->msr_774)) return;
            if (s->hwp_pkg_supported) {
                if (!read_msr(0x772, s->msr_772)) return;
                s->pkg_read = 1;
            }
        }
    }

    s->valid = 1;
}

static bool supported_machine() {
    if (!target_kernel(version)) return false;
    uint32_t a, b, c, d;
    cpuid_leaf(0, 0, &a, &b, &c, &d);
    if (a < 0x1a || b != 0x756e6547 || d != 0x49656e69 || c != 0x6c65746e) return false;
    cpuid_leaf(1, 0, &a, &b, &c, &d);
    if (a != 0x906a3 || (c & (1u << 31))) return false;
    cpuid_leaf(6, 0, &a, &b, &c, &d);
    if ((a & (1u << 7)) == 0) return false;
    cpuid_leaf(7, 0, &a, &b, &c, &d);
    if ((d & (1u << 15)) == 0) return false;
    cpuid_leaf(0x80000000u, 0, &a, &b, &c, &d);
    if (a < 0x80000004u) return false;
    uint32_t brand[13] {};
    for (unsigned j = 0; j < 3; ++j) {
        auto *p = &brand[j * 4];
        cpuid_leaf(0x80000002u + j, 0, p, p + 1, p + 2, p + 3);
    }
    return strcmp(reinterpret_cast<const char *>(brand),
                  "12th Gen Intel(R) Core(TM) i9-12900H") == 0;
}

static bool validate_core_cache() {
    if (!cpu_count || *cpu_count != 20) return false;
    unsigned pcores = 0, ecores = 0;
    uint32_t lowest_pcore_cap = 255;
    for (int i = 0; i < 20; ++i) {
        const auto &s = g_ctx.cpus[i];
        const uint32_t hi = static_cast<uint8_t>(s.msr_771);
        if (!s.valid || !s.pm_enabled || (s.msr_774 & (1ULL << 42)) ||
            (i == 0 && static_cast<uint8_t>(s.msr_1ad) != 50)) return false;
        if (s.core_type == 0x40 && (hi == 63 || hi == 64)) {
            if (hi < lowest_pcore_cap) lowest_pcore_cap = hi;
            ++pcores;
        } else if (s.core_type == 0x20 && hi == 38) {
            ++ecores;
        } else {
            return false;
        }
    }
    if (pcores != 12 || ecores != 8 || lowest_pcore_cap != 63) return false;
    for (int i = 0; i < 20; ++i)
        __atomic_store_n(&g_core_type[i], static_cast<uint8_t>(g_ctx.cpus[i].core_type), __ATOMIC_RELAXED);
    __atomic_store_n(&g_pcore_highest, lowest_pcore_cap, __ATOMIC_RELAXED);
    __atomic_store_n(&g_ecore_highest, 38u, __ATOMIC_RELAXED);
    return true;
}

static void hooked_xcpm_set_pstate(uint32_t desired) {
    // Lilu 1.7.2 routeMultiple populates the trampoline before redirecting.
    auto original = reinterpret_cast<xcpm_set_pstate_fn>(
        __atomic_load_n(&g_original, __ATOMIC_ACQUIRE));
    if (!__atomic_load_n(&g_enable, __ATOMIC_ACQUIRE)) {
        original(desired);
        return;
    }
    // Preserve the caller's interrupt state. Never start a conversion in a
    // preemptible context, or use a request if the original call changed CPU.
    const int cpu = interrupts_enabled() ? -1 : cpu_number();
    original(desired);
    __sync_fetch_and_add(&g_hook_calls, 1);
    if (cpu < 0 || cpu >= 20 || interrupts_enabled() || cpu_number() != cpu) {
        __sync_fetch_and_add(&g_context_skips, 1);
        return;
    }
    if (__atomic_load_n(&g_core_type[cpu], __ATOMIC_RELAXED) != 0x40) return;

    uint64_t pm = 0;
    if (!read_msr(0x770, pm) || !(pm & 1ULL)) {
        return;
    }

    uint64_t req = 0;
    if (!read_msr(0x774, req)) return;
    // A lower OS cap can reflect battery, temperature, or another system limit.
    // The output max is 63, so an already-converted request cannot match again.
    if ((req & (1ULL << 42)) || ((req >> 8) & 0xffu) != 50) return;
    const uint32_t cap = __atomic_load_n(&g_pcore_highest, __ATOMIC_RELAXED);
    if (cap != 63) return;
    uint32_t r_min = static_cast<uint32_t>((req >> 0) & 0xFFu);
    uint32_t r_max = static_cast<uint32_t>((req >> 8) & 0xFFu);
    uint32_t r_des = static_cast<uint32_t>((req >> 16) & 0xFFu);

    if (r_min > r_max || r_des > r_max) return;
    uint32_t n_max = scale_adl_pcore(r_max, cap);
    uint32_t n_des = (r_des > 0) ? scale_adl_pcore(r_des, n_max) : 0;
    uint32_t n_min = r_min;

    uint64_t new_req = (req & ~0x00FFFFFFULL)
                     | (static_cast<uint64_t>(n_min & 0xFFu) << 0)
                     | (static_cast<uint64_t>(n_max & 0xFFu) << 8)
                     | (static_cast<uint64_t>(n_des & 0xFFu) << 16);

    if (new_req != req) {
        if (!__atomic_load_n(&g_enable, __ATOMIC_ACQUIRE)) return;
        if (interrupts_enabled() || cpu_number() != cpu) {
            __sync_fetch_and_add(&g_context_skips, 1);
            return;
        }
        if (try_write(0x774, new_req) != 0) {
            __sync_fetch_and_add(&g_write_errors, 1);
            __atomic_store_n(&g_enable, 0, __ATOMIC_RELEASE);
            return;
        }
        g_last_raw_msr = req;
        g_last_scaled_msr = new_req;
        __sync_fetch_and_add(&g_writes_774, 1);
    }
}

static const char *core_type_name(uint32_t t) {
    if (t == 0x40u) return "P";
    if (t == 0x20u) return "E";
    return "?";
}

static int append_fmt(int pos, int cap, int n) {
    if (n <= 0) return pos;
    if (pos + n >= cap) return cap - 1;
    return pos + n;
}

static void run_probe_and_format(void) {
    bzero(&g_ctx, sizeof(g_ctx));
    bzero(g_dump_buf, sizeof(g_dump_buf));

    mp_rendezvous_no_intrs(probe_cpu_cb, &g_ctx);
    // Read-only snapshots never mutate the active limits.
    if (!__atomic_load_n(&g_enable, __ATOMIC_ACQUIRE) && !validate_core_cache()) {
        __atomic_store_n(&g_pcore_highest, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&g_ecore_highest, 0u, __ATOMIC_RELAXED);
    }

    int pos = 0;
    int cap = static_cast<int>(sizeof(g_dump_buf));
    int ncpus = *cpu_count;
    if (ncpus < 1) ncpus = 1;
    if (ncpus > HWP_MAX_CPUS) ncpus = HWP_MAX_CPUS;

    const struct hwp_cpu_sample *c0 = &g_ctx.cpus[0];
    uint64_t r1ad = c0->msr_1ad;
    int n = snprintf(g_dump_buf + pos, static_cast<size_t>(cap - pos),
                     "real_ncpus=%d max_leaf=0x%x hwp=%u hwp_pkg=%u enable=%d "
                     "msr_1ad=0x%016llx(b0=%u,b1=%u,b2=%u,b3=%u,b4=%u,b5=%u,b6=%u,b7=%u) "
                     "msr_1b1=0x%016llx\n",
                     ncpus, c0->max_leaf, c0->hwp_supported, c0->hwp_pkg_supported, g_enable,
                     static_cast<unsigned long long>(r1ad),
                     static_cast<unsigned>((r1ad >> 0) & 0xFFu),
                     static_cast<unsigned>((r1ad >> 8) & 0xFFu),
                     static_cast<unsigned>((r1ad >> 16) & 0xFFu),
                     static_cast<unsigned>((r1ad >> 24) & 0xFFu),
                     static_cast<unsigned>((r1ad >> 32) & 0xFFu),
                     static_cast<unsigned>((r1ad >> 40) & 0xFFu),
                     static_cast<unsigned>((r1ad >> 48) & 0xFFu),
                     static_cast<unsigned>((r1ad >> 56) & 0xFFu),
                     static_cast<unsigned long long>(c0->msr_1b1));
    pos = append_fmt(pos, cap, n);

    for (int i = 0; i < ncpus && pos < cap - 256; i++) {
        const struct hwp_cpu_sample *s = &g_ctx.cpus[i];
        if (!s->valid) {
            n = snprintf(g_dump_buf + pos, static_cast<size_t>(cap - pos),
                         "cpu=%02d valid=0\n", i);
            pos = append_fmt(pos, cap, n);
            continue;
        }
        unsigned cap_hi   = static_cast<unsigned>((s->msr_771 >> 0) & 0xFFu);
        unsigned cap_guar = static_cast<unsigned>((s->msr_771 >> 8) & 0xFFu);
        unsigned cap_eff  = static_cast<unsigned>((s->msr_771 >> 16) & 0xFFu);
        unsigned cap_lo   = static_cast<unsigned>((s->msr_771 >> 24) & 0xFFu);

        unsigned req_min  = static_cast<unsigned>((s->msr_774 >> 0) & 0xFFu);
        unsigned req_max  = static_cast<unsigned>((s->msr_774 >> 8) & 0xFFu);
        unsigned req_des  = static_cast<unsigned>((s->msr_774 >> 16) & 0xFFu);
        unsigned req_epp  = static_cast<unsigned>((s->msr_774 >> 24) & 0xFFu);
        unsigned pkg_ctrl = static_cast<unsigned>((s->msr_774 >> 42) & 0x1u);

        unsigned pkg_min  = static_cast<unsigned>((s->msr_772 >> 0) & 0xFFu);
        unsigned pkg_max  = static_cast<unsigned>((s->msr_772 >> 8) & 0xFFu);
        unsigned pkg_des  = static_cast<unsigned>((s->msr_772 >> 16) & 0xFFu);
        unsigned pkg_epp  = static_cast<unsigned>((s->msr_772 >> 24) & 0xFFu);

        n = snprintf(g_dump_buf + pos, static_cast<size_t>(cap - pos),
                     "cpu=%02d apic=%02u type=%s(0x%02x) pm_en=%llu "
                     "cap=0x%016llx(hi=%u,guar=%u,eff=%u,lo=%u) "
                     "req=0x%016llx(min=%u,max=%u,des=%u,epp=0x%02x,pkg_ctrl=%u) "
                     "pkg_req=0x%016llx(min=%u,max=%u,des=%u,epp=0x%02x) "
                     "therm=0x%016llx\n",
                     i, s->apic_id, core_type_name(s->core_type), s->core_type,
                     static_cast<unsigned long long>(s->msr_770),
                     static_cast<unsigned long long>(s->msr_771), cap_hi, cap_guar, cap_eff, cap_lo,
                     static_cast<unsigned long long>(s->msr_774), req_min, req_max, req_des, req_epp, pkg_ctrl,
                     static_cast<unsigned long long>(s->msr_772), pkg_min, pkg_max, pkg_des, pkg_epp,
                     static_cast<unsigned long long>(s->msr_19c));
        pos = append_fmt(pos, cap, n);
    }

    if (pos >= cap) pos = cap - 1;
    g_dump_buf[pos] = '\0';
    g_dump_len = static_cast<size_t>(pos) + 1;
}

static int adlhwp_dump_handler SYSCTL_HANDLER_ARGS {
    if (!__atomic_load_n(&g_route_ok, __ATOMIC_ACQUIRE) || *cpu_count != 20)
        return ENOTSUP;
    (void)oidp;
    (void)arg1;
    (void)arg2;

    if (req->newptr != USER_ADDR_NULL) {
        return EPERM;
    }

    if (__sync_lock_test_and_set(&g_probe_busy, 1) != 0) {
        return EBUSY;
    }

    int err = 0;
    if (req->oldptr == USER_ADDR_NULL) {
        run_probe_and_format();
        g_has_cached_dump = 1;
        err = SYSCTL_OUT(req, g_dump_buf, g_dump_len);
    } else {
        if (g_has_cached_dump) {
            g_has_cached_dump = 0;
        } else {
            run_probe_and_format();
        }
        err = SYSCTL_OUT(req, g_dump_buf, g_dump_len);
    }

    __sync_lock_release(&g_probe_busy);
    return err;
}

static void format_stats(void) {
    bzero(g_stats_buf, sizeof(g_stats_buf));
    int cap = static_cast<int>(sizeof(g_stats_buf));
    int n = snprintf(g_stats_buf, static_cast<size_t>(cap),
                      "route_ok=%d enable=%d scale_min=0 "
                     "pcore_highest=%u ecore_highest=%u hook_calls=%llu "
                     "writes_774=%llu writes_772=0 last_raw=0x%016llx last_scaled=0x%016llx "
                     "read_errors=%llu write_errors=%llu context_skips=%llu\n",
                     g_route_ok,
                     g_enable,
                     g_pcore_highest, g_ecore_highest,
                     static_cast<unsigned long long>(g_hook_calls),
                     static_cast<unsigned long long>(g_writes_774),
                     static_cast<unsigned long long>(g_last_raw_msr),
                     static_cast<unsigned long long>(g_last_scaled_msr),
                     static_cast<unsigned long long>(g_read_errors),
                     static_cast<unsigned long long>(g_write_errors),
                     static_cast<unsigned long long>(g_context_skips));
    int pos = append_fmt(0, cap, n);
    if (pos >= cap) pos = cap - 1;
    g_stats_buf[pos] = '\0';
    g_stats_len = static_cast<size_t>(pos) + 1;
}

static int adlhwp_stats_handler SYSCTL_HANDLER_ARGS {
    (void)oidp;
    (void)arg1;
    (void)arg2;

    if (req->newptr != USER_ADDR_NULL) {
        return EPERM;
    }

    if (__sync_lock_test_and_set(&g_stats_busy, 1) != 0) {
        return EBUSY;
    }

    int err = 0;
    if (req->oldptr == USER_ADDR_NULL) {
        format_stats();
        g_has_cached_stats = 1;
        err = SYSCTL_OUT(req, g_stats_buf, g_stats_len);
    } else {
        if (g_has_cached_stats) {
            g_has_cached_stats = 0;
        } else {
            format_stats();
        }
        err = SYSCTL_OUT(req, g_stats_buf, g_stats_len);
    }

    __sync_lock_release(&g_stats_busy);
    return err;
}

static int adlhwp_enable_handler SYSCTL_HANDLER_ARGS {
    (void)arg1;
    (void)arg2;
    int val = g_enable;
    int err = sysctl_handle_int(oidp, &val, 0, req);
    if (err == 0 && req->newptr != USER_ADDR_NULL) {
        if (val != 0 && val != 1) return EINVAL;
        if (__sync_lock_test_and_set(&g_probe_busy, 1) != 0) return EBUSY;
        if (val == 0) {
            __atomic_store_n(&g_enable, 0, __ATOMIC_RELEASE);
        } else if (!__atomic_load_n(&g_enable, __ATOMIC_ACQUIRE)) {
            if (!__atomic_load_n(&g_route_ok, __ATOMIC_ACQUIRE) || *cpu_count != 20 || g_write_errors) {
                err = ENOTSUP;
            } else {
                bzero(&g_ctx, sizeof(g_ctx));
                mp_rendezvous_no_intrs(probe_cpu_cb, &g_ctx);
                if (validate_core_cache()) __atomic_store_n(&g_enable, 1, __ATOMIC_RELEASE);
                else err = ENOTSUP;
            }
        }
        g_has_cached_dump = 0;
        __sync_lock_release(&g_probe_busy);
    }
    return err;
}

SYSCTL_NODE(_debug, OID_AUTO, adlhwp, CTLFLAG_RD | CTLFLAG_LOCKED, 0, "Alder Lake P-core HWP scaling");
SYSCTL_PROC(_debug_adlhwp, OID_AUTO, dump,
            CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_ANYBODY,
            nullptr, 0, adlhwp_dump_handler, "A", "Read-only per-CPU HWP MSR dump");
SYSCTL_PROC(_debug_adlhwp, OID_AUTO, stats,
            CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_ANYBODY,
            nullptr, 0, adlhwp_stats_handler, "A", "ADLHWPScale runtime stats");
SYSCTL_PROC(_debug_adlhwp, OID_AUTO, enable,
            CTLTYPE_INT | CTLFLAG_RW,
            nullptr, 0, adlhwp_enable_handler, "I", "Enable P-core HWP unit scaling (0/1)");

static void on_patcher_load(void *user, KernelPatcher &patcher) {
    (void)user;

    const auto symbol = [&patcher](const char *name) -> mach_vm_address_t {
        auto addr = patcher.solveSymbol(KernelPatcher::KernelID, name);
        if (!addr || patcher.getError() != KernelPatcher::Error::NoError) {
            SYSLOG("adlhwp", "unavailable kernel helper: %s", name);
            patcher.clearError();
            return 0;
        }
        return addr;
    };
    cpu_number = reinterpret_cast<decltype(cpu_number)>(symbol("_cpu_number"));
    interrupts_enabled = reinterpret_cast<decltype(interrupts_enabled)>(symbol("_ml_get_interrupts_enabled"));
    cpu_count = reinterpret_cast<decltype(cpu_count)>(symbol("_real_ncpus"));
    mp_rendezvous_no_intrs = reinterpret_cast<decltype(mp_rendezvous_no_intrs)>(
        symbol("_mp_rendezvous_no_intrs"));
    try_read = reinterpret_cast<decltype(try_read)>(symbol("_rdmsr_carefully"));
    try_write = reinterpret_cast<decltype(try_write)>(symbol("_wrmsr_carefully"));
    const auto base = symbol("_xcpm_enable_pstate_ctrs");
    const auto end = symbol("_xcpm_get_deadline");
    if (!cpu_number || !cpu_count || !interrupts_enabled || !mp_rendezvous_no_intrs || !try_read ||
        !try_write || !base || end <= base || end - base > 0x2000) return;
    if (!msr_abi_matches(reinterpret_cast<const void *>(try_read),
                         reinterpret_cast<const void *>(try_write))) {
        SYSLOG("adlhwp", "guarded MSR helper ABI changed");
        return;
    }
    const auto fn = unique_setter(reinterpret_cast<const uint8_t *>(base), end - base);
    if (!fn) {
        SYSLOG("adlhwp", "XCPM setter missing or ambiguous; left unmodified");
        return;
    }
    KernelPatcher::RouteRequest request(nullptr, hooked_xcpm_set_pstate, g_original);
    request.from = reinterpret_cast<mach_vm_address_t>(fn);
    if (!patcher.routeMultiple(KernelPatcher::KernelID, &request, 1) ||
        !g_original || patcher.getError() != KernelPatcher::Error::NoError) {
        SYSLOG("adlhwp", "routeMultiple failed (%d)", static_cast<int>(patcher.getError()));
        patcher.clearError();
        return;
    }
    __atomic_store_n(&g_route_ok, 1, __ATOMIC_RELEASE);
}

static void adlhwp_plugin_start() {
    if (!supported_machine()) return;

    sysctl_register_oid(&sysctl__debug_adlhwp);
    sysctl_register_oid(&sysctl__debug_adlhwp_dump);
    sysctl_register_oid(&sysctl__debug_adlhwp_stats);
    sysctl_register_oid(&sysctl__debug_adlhwp_enable);

    auto err = lilu.onPatcherLoad(on_patcher_load, nullptr);
    if (err != LiluAPI::Error::NoError) {
        SYSLOG("adlhwp", "onPatcherLoad failed: %d", static_cast<int>(err));
    }
}

static const char *bootargOff[] = { "-adlhwp_off" };
static const char *bootargDebug[] = { "-adlhwp_dbg" };
static const char *bootargBeta[] = { "-adlhwp_beta" };

PluginConfiguration ADDPR(config) {
    xStringify(PRODUCT_NAME),
    parseModuleVersion(xStringify(MODULE_VERSION)),
    LiluAPI::AllowNormal,
    bootargOff,
    arrsize(bootargOff),
    bootargDebug,
    arrsize(bootargDebug),
    bootargBeta,
    arrsize(bootargBeta),
    KernelVersion::Tahoe,
    KernelVersion::Tahoe,
    adlhwp_plugin_start
};

KMOD_EXPLICIT_DECL(local.adlhwp.ADLHWPScale, "1.2.0", ADDPR(kern_start), ADDPR(kern_stop))
kmod_start_func_t *_realmain = ADDPR(kern_start);
kmod_stop_func_t *_antimain = ADDPR(kern_stop);
int _kmod_info_size = sizeof(kmod_info_t);

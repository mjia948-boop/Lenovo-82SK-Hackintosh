#include <cassert>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>
#include <string>
#include <map>
using mach_vm_address_t = uintptr_t;
#include "../src/guard.hpp"
static const char *version=expected_version;
struct Request { void *newptr; };
#define SYSCTL_HANDLER_ARGS (void *oidp, void *arg1, int arg2, Request *req)
#undef USER_ADDR_NULL
#define USER_ADDR_NULL nullptr
static int sysctl_handle_int(void *, int *value, int, Request *req) {
    if (req->newptr) *value=*static_cast<int *>(req->newptr);
    return 0;
}
#define SYSLOG(...) do {} while(0)
struct KernelPatcher {
    enum class Error { NoError, Missing };
    static constexpr unsigned KernelID=0;
    std::map<std::string,uintptr_t> table;
    Error err=Error::NoError;
    uintptr_t routed=0, original=0;
    bool fail=false;
    Error getError() const { return err; }
    void clearError() { err=Error::NoError; }
    uintptr_t solveSymbol(unsigned id, const char *name) {
        if (!table.count(name)) { err=Error::Missing; return 0; }
        return table.at(name);
    }
    struct RouteRequest {
        const char *symbol;
        uintptr_t to, *org, from=0;
        template<typename T> RouteRequest(const char *s,T t,uintptr_t &o)
            : symbol(s), to(reinterpret_cast<uintptr_t>(t)), org(&o) {}
    };
    bool routeMultiple(unsigned id, RouteRequest *r,unsigned count) {
        if (fail) { err=Error::Missing; return false; }
        assert(count==1 && !r->symbol && r->org && r->to && r->from);
        *r->org=original;
        routed=r->from;
        // Exercise the hook before routeMultiple returns, as Lilu allows.
        reinterpret_cast<void (*)(uint32_t)>(r->to)(20);
        return true;
    }
};

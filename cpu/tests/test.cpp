static int logical=20, index_now=0, original_calls=0, reads_for_test=0, writes_for_test=0;
static uint32_t fail_id=0;
static uint64_t msr_raw=0, pm_flag=1;
static bool fail_write=false;
static bool irq=false, migrate=false, late_migrate=false;
static int enabled() { return irq; }
static int which() { return index_now; }
static int load(uint32_t id, uint32_t *lo, uint32_t *hi) {
    ++reads_for_test;
    if (id==0x774 && late_migrate) ++index_now;
    if (id==fail_id) return 1;
    assert(id==0x770 || id==0x774);
    uint64_t v=id==0x770 ? pm_flag : msr_raw;
    *lo=static_cast<uint32_t>(v);
    *hi=static_cast<uint32_t>(v>>32);
    return 0;
}
static int save(uint32_t id, uint64_t value) {
    assert(id==0x774 && g_enable && index_now>=0 && index_now<12);
    if (fail_write) return 1;
    msr_raw=value;
    ++writes_for_test;
    return 0;
}
static void os_setter(uint32_t) { ++original_calls; if (migrate) ++index_now; }
// This data is made up for tests, not captured from an MSR dump.
static int package_threads=0;
static void gather(void (*callback)(void *), void *ctx) {
    assert(callback==probe_cpu_cb && ctx==&g_ctx);
    for (int i=0;i<20;i++) {
        auto &r=g_ctx.cpus[i];
        r.valid=1;
        r.pm_enabled=1;
        r.msr_1ad=50;
        r.core_type=i<12 ? 0x40 : 0x20;
        r.msr_771=i<12 ? 63+(i%2) : 38;
        r.msr_774=0x80000004ULL | (50ULL<<8) | (uint64_t(10+i)<<16);
        if (i<package_threads) r.msr_774|=1ULL<<42;
    }
}
static int request(int value) {
    Request r{&value};
    return adlhwp_enable_handler(nullptr,nullptr,0,&r);
}
static void check_no_write(uint64_t initial) {
    msr_raw=initial;
    int before=writes_for_test;
    hooked_xcpm_set_pstate(50);
    assert(msr_raw==initial && writes_for_test==before);
}

int main(int argc,char **argv) {
    assert(argc==4);
    std::ifstream kernel(argv[1], std::ios::binary);
    size_t bytes=std::stoull(argv[3]);
    std::vector<uint8_t> slice(bytes);
    kernel.seekg(std::stoll(argv[2]));
    kernel.read(reinterpret_cast<char *>(slice.data()),bytes);
    assert(kernel);
    auto *matched=unique_setter(slice.data(),bytes);
    assert(matched);
    size_t rel=matched-slice.data();
    printf("PASS unique match in test window +0x%zx, length 0x%zx\n",rel,bytes);
    assert(!unique_setter(nullptr,bytes) && !unique_setter(slice.data(),0));
    assert(!unique_setter(slice.data(),0x2001) && !unique_setter(slice.data(),rel+0x168+11));
    if (const auto *expected=std::getenv("EXPECT_RELATIVE")) {
        assert(rel==std::stoull(expected));
        puts("PASS dSYM confirms exact _xcpm_set_pstate address");
    }
    auto mutation=slice;
    mutation[rel+0x168]^=1;
    assert(!unique_setter(mutation.data(),bytes));
    mutation=slice;
    mutation[rel]^=1;
    assert(!unique_setter(mutation.data(),bytes));
    std::vector<uint8_t> synthetic(0x1900,0);
    constexpr size_t pattern_size=0x168+12;
    memcpy(synthetic.data()+0x1190,matched,pattern_size);
    assert(unique_setter(synthetic.data(),synthetic.size())==synthetic.data()+0x1190);
    memcpy(synthetic.data()+0x200,matched,pattern_size);
    assert(!unique_setter(synthetic.data(),synthetic.size()));
    assert(target_kernel(expected_version));
    version="Darwin Kernel Version 24.6.0"; assert(!supported_machine());
    version="Darwin Kernel Version 25.6.0"; assert(!supported_machine());
    std::string drift=expected_version;
    drift[drift.find("702.20")]='8'; version=drift.c_str();
    assert(!supported_machine());
    version=expected_version;
    assert(supported_machine());
    std::vector<uint8_t> bad(read_abi,read_abi+sizeof(read_abi));
    bad[4]^=1;
    assert(!msr_abi_matches(bad.data(),write_abi));
    assert(!msr_abi_matches(read_abi,bad.data()));
    printf("PASS 12900H identity, Darwin policy, relocated fixture, missing/duplicate/damaged signature\n");
    KernelPatcher k;
    k.original=reinterpret_cast<uintptr_t>(os_setter);
    k.table={{"_cpu_number",reinterpret_cast<uintptr_t>(which)},
             {"_ml_get_interrupts_enabled",reinterpret_cast<uintptr_t>(enabled)},
             {"_mp_rendezvous_no_intrs",reinterpret_cast<uintptr_t>(gather)},
             {"_real_ncpus",reinterpret_cast<uintptr_t>(&logical)},
             {"_rdmsr_carefully",reinterpret_cast<uintptr_t>(read_abi)},
             {"_wrmsr_carefully",reinterpret_cast<uintptr_t>(write_abi)},
             {"_xcpm_enable_pstate_ctrs",reinterpret_cast<uintptr_t>(slice.data())},
             {"_xcpm_get_deadline",reinterpret_cast<uintptr_t>(slice.data()+bytes)}};
    for (const auto &entry:k.table) {
        auto copy=k;
        copy.table.erase(entry.first);
        on_patcher_load(nullptr,copy);
        assert(!copy.routed && !g_route_ok && request(1)==ENOTSUP);
    }
    k.fail=true;
    on_patcher_load(nullptr,k); assert(!g_route_ok && !k.routed);
    k.fail=false;
    on_patcher_load(nullptr,k);
    assert(g_route_ok && k.routed==reinterpret_cast<uintptr_t>(matched) && !g_enable);
    assert(original_calls==1);
    try_read=load; try_write=save;
    check_no_write(0x323204);
    assert(reads_for_test==0 && original_calls==2 && request(2)==EINVAL);
    package_threads=20;
    assert(request(1)==ENOTSUP && !g_enable);
    package_threads=1;
    assert(request(1)==ENOTSUP && !g_enable);
    package_threads=0;
    logical=19; assert(request(1)==ENOTSUP && !g_enable);
    logical=20;
    assert(request(1)==0 && g_enable && g_pcore_highest==63 && g_ecore_highest==38);
    assert(writes_for_test==0 && reads_for_test==0);
    irq=true; check_no_write(0x323204); irq=false;
    migrate=true; check_no_write(0x323204); migrate=false;
    late_migrate=true; check_no_write(0x323204); late_migrate=false;
    assert(g_context_skips==3 && writes_for_test==0);
    puts("PASS early trampoline invocation, changed helper ABI, preemptible and migrated CPU rejection");
    for (int n=0;n<20;n++) {
        index_now=n;
        msr_raw=g_ctx.cpus[n].msr_774;
        int before=writes_for_test;
        hooked_xcpm_set_pstate(50);
        assert(writes_for_test-before==(n<12));
        check_no_write(msr_raw);
    }
    index_now=0;
    for (unsigned max=0;max<256;++max) {
        for (unsigned des=0;des<256;++des) {
            uint64_t init=0x80000004ULL | (max<<8) | (des<<16);
            if (max!=50 || des>50) { check_no_write(init); continue; }
            msr_raw=init;
            int before=writes_for_test;
            hooked_xcpm_set_pstate(50);
            unsigned expected=(des*100000+78740)/78741;
            if (expected>63) expected=63;
            assert(writes_for_test==before+1 && msr_raw==(0x80003f04ULL | (expected<<16)));
        }
    }
    check_no_write(1ULL<<42 | 0x323204); check_no_write(0x323239);
    pm_flag=0; check_no_write(0x323204); pm_flag=1;
    index_now=-1; check_no_write(0x323204); index_now=20; check_no_write(0x323204);
    index_now=0; fail_id=0x770; check_no_write(0x323204);
    fail_id=0x774; check_no_write(0x323204); assert(g_read_errors==2);
    fail_id=0;
    assert(request(0)==0 && !g_enable);
    check_no_write(0x323204);
    assert(request(1)==0 && g_enable);
    fail_write=true; check_no_write(0x323204);
    assert(!g_enable && g_write_errors==1 && request(1)==ENOTSUP);
    printf("PASS eight missing symbols, route failure, login on/off, synthetic per-core, mixed and package requests, "
           "65536 limits, E-cores, PM off, error paths; mocked writes only\n");
}

// User-space, read-only compatibility check. No CLI tools, Python or root needed.
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "guard.hpp"

using Bytes = std::vector<uint8_t>;
static void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}
static const uint8_t *span(const Bytes &b, uint64_t off, size_t len) {
    require(off<=b.size() && len<=b.size()-off, "内核文件不完整");
    return b.data()+off;
}
template <class T> static T get(const Bytes &b, uint64_t off) {
    T r;
    memcpy(&r,span(b,off,sizeof(T)),sizeof(T));
    return r;
}
struct Symbol {
    const char *name;
    uint64_t address=0;
};
int main(int argc, char **argv) {
    if (argc>2) { fprintf(stderr,"Usage: check-adlhwp [kernel]\n"); return 64; }
    const char *path=argc==2?argv[1]:"/System/Library/Kernels/kernel";
    try {
        std::ifstream in(path,std::ios::binary | std::ios::ate);
        require(in.good(),"无法读取内核文件");
        const auto length=in.tellg();
        require(length>0 && length<=512*1024*1024,"内核文件大小不符合预期");
        Bytes b(static_cast<size_t>(length));
        require(bool(in.seekg(0).read(reinterpret_cast<char *>(b.data()),length)),"内核读取不完整");
        auto h=get<mach_header_64>(b,0);
        require(h.magic==MH_MAGIC_64 && h.cputype==CPU_TYPE_X86_64 && h.filetype==MH_EXECUTE,
                "需要 Intel x86_64 的独立正式内核");
        std::vector<segment_command_64> segments;
        symtab_command tab{};
        size_t pos=sizeof(h);
        span(b,pos,h.sizeofcmds);
        const auto last=pos+h.sizeofcmds;
        for (uint32_t n=0; n<h.ncmds; ++n) {
            const auto cmd=get<load_command>(b,pos);
            require(cmd.cmdsize>=sizeof(cmd) && cmd.cmdsize<=last-pos,"内核段边界异常");
            if (cmd.cmd==LC_SEGMENT_64) {
                require(cmd.cmdsize>=sizeof(segment_command_64),"段记录截断");
                auto seg=get<segment_command_64>(b,pos);
                span(b,seg.fileoff,seg.filesize);
                segments.push_back(seg);
            } else if (cmd.cmd==LC_SYMTAB) {
                require(!tab.nsyms && cmd.cmdsize>=sizeof(tab),"符号表异常");
                tab=get<symtab_command>(b,pos);
            }
            pos+=cmd.cmdsize;
        }
        require(pos==last && tab.nsyms && tab.strsize,"缺少内核符号表");
        span(b,tab.symoff,static_cast<uint64_t>(tab.nsyms)*sizeof(nlist_64));
        auto *names=reinterpret_cast<const char *>(span(b,tab.stroff,tab.strsize));
        Symbol symbols[]={{"_version"},{"_xcpm_enable_pstate_ctrs"},{"_xcpm_get_deadline"},
                          {"_rdmsr_carefully"},{"_wrmsr_carefully"},{"_mp_rendezvous_no_intrs"},
                          {"_cpu_number"},{"_real_ncpus"},{"_ml_get_interrupts_enabled"}};
        for (uint64_t i=0;i<tab.nsyms;++i) {
            auto item=get<nlist_64>(b,tab.symoff+i*sizeof(nlist_64));
            if ((item.n_type&N_STAB) || (item.n_type&N_TYPE)!=N_SECT || !item.n_value) continue;
            auto j=item.n_un.n_strx;
            require(j<tab.strsize && memchr(names+j,0,tab.strsize-j),"符号名损坏");
            for (auto &sym:symbols) {
                if (strcmp(sym.name,names+j)) continue;
                require(!sym.address,"内核符号重复");
                sym.address=item.n_value;
            }
        }
        for (auto &sym:symbols) {
            if (!sym.address) throw std::runtime_error(std::string("缺少内核符号 ")+sym.name);
        }
        auto resolve=[&](uint64_t va, size_t n, bool code=true) {
            for (const auto &seg:segments) {
                if (va<seg.vmaddr || va-seg.vmaddr>=seg.filesize) continue;
                const auto at=va-seg.vmaddr;
                require(n<=seg.filesize-at && at<=seg.vmsize && n<=seg.vmsize-at &&
                        (!code || (seg.initprot&VM_PROT_EXECUTE)),"内核符号不在预期段中");
                return span(b,seg.fileoff+at,n);
            }
            throw std::runtime_error("符号无法映射到内核文件");
        };
        const auto *v=resolve(symbols[0].address,sizeof(expected_version),false);
        const bool version_ok=v[sizeof(expected_version)-1]==0 &&
                              target_kernel(reinterpret_cast<const char *>(v));
        require(msr_abi_matches(resolve(symbols[3].address,sizeof(read_abi)),
                                resolve(symbols[4].address,sizeof(write_abi))), "受保护的寄存器读写接口有变化");
        resolve(symbols[5].address,1); resolve(symbols[6].address,1);
        resolve(symbols[7].address,4,false); resolve(symbols[8].address,1);
        auto start=symbols[1].address, end=symbols[2].address;
        require(start<end && end-start<=0x2000,"内核调频函数范围有变化");
        auto *base=resolve(start,end-start);
        auto *fn=unique_setter(base,end-start);
        require(fn,"内核调频函数没有唯一匹配");
        if (!version_ok) throw std::runtime_error("内核版本不符，仅接受 macOS 26.7.4 25G429 正式版");
        printf("CPU 内核预检通过 · 25G429 · 9 个符号齐全，读写接口和调频函数匹配。\n");
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr,"CPU 内核预检未通过，请保持调频插件关闭。%s\n",e.what());
        return 1;
    }
}

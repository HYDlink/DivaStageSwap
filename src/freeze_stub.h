#pragma once
// 摄影棚定格用的 pv_data::ctrl 定格桩（手写 x64 机器码）。
// 不在函数入口挂 Hook（X Song Pack 的 XSongPack.dll 已用 Detours 挂了 0x24EB50，叠加会闪退）；
// 只在摄影棚运行期间把 pv_game::ctrl 里的 call 0x24EB50 改为 call 定格桩，结束后改回。
// 不定格时原样 jmp 到 0x24EB50（不动栈、返回地址和参数寄存器，只用易失的 rax）；
// 定格时若 rcx 等于 *frozenSlot，直接返回 [rcx+timeOffset]，与原生暂停门 0x24EC01 相同。
#include <windows.h>
#include <cstdint>
#include <algorithm>
#include <cstring>

namespace diva::stageswap {

constexpr size_t kFreezeStubSize=45;
constexpr size_t kFreezeStubTargetOffset=37;

// 在 anchor 的 ±2GB 内分配可执行页（供 E8 rel32 调用点直接指向）。
inline void* AllocNear(uintptr_t anchor) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran=si.dwAllocationGranularity;
    const uintptr_t span=0x7FF00000;
    const uintptr_t lo=anchor>span+gran?anchor-span:gran;
    const uintptr_t hi=anchor+span;
    for(uintptr_t a=(anchor+gran-1)&~(gran-1);a<hi;) {
        MEMORY_BASIC_INFORMATION mbi{};
        if(!VirtualQuery(reinterpret_cast<void*>(a),&mbi,sizeof(mbi))) break;
        if(mbi.State==MEM_FREE)
            if(void* p=VirtualAlloc(reinterpret_cast<void*>(a),4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE)) return p;
        const uintptr_t next=reinterpret_cast<uintptr_t>(mbi.BaseAddress)+mbi.RegionSize;
        a=((std::max)(next,a+gran)+gran-1)&~(gran-1);
    }
    for(uintptr_t a=(anchor&~(gran-1))-gran;a>lo;a-=gran) {
        MEMORY_BASIC_INFORMATION mbi{};
        if(!VirtualQuery(reinterpret_cast<void*>(a),&mbi,sizeof(mbi))) continue;
        if(mbi.State==MEM_FREE)
            if(void* p=VirtualAlloc(reinterpret_cast<void*>(a),4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE)) return p;
    }
    return nullptr;
}

// 定格桩分配在 anchor 附近（anchor=0 时任意地址）。
inline void* BuildFreezeStub(const uintptr_t* frozenSlot,int32_t timeOffset,uintptr_t anchor=0) {
    auto* p=static_cast<uint8_t*>(anchor?AllocNear(anchor):VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    if(!p) return nullptr;
    const uint64_t slot=reinterpret_cast<uint64_t>(frozenSlot);
    uint8_t code[kFreezeStubSize]={
        0x48,0xB8, 0,0,0,0,0,0,0,0,   // 0:  mov rax, frozenSlot
        0x48,0x8B,0x00,               // 10: mov rax, [rax]
        0x48,0x85,0xC0,               // 13: test rax, rax
        0x74,0x0D,                    // 16: jz pass
        0x48,0x39,0xC8,               // 18: cmp rax, rcx
        0x75,0x08,                    // 21: jne pass
        0x48,0x8B,0x81, 0,0,0,0,      // 23: mov rax, [rcx+timeOffset]
        0xC3,                         // 30: ret
        0xFF,0x25,0x00,0x00,0x00,0x00,// 31: pass: jmp [rip+0]
        0,0,0,0,0,0,0,0,              // 37: 下一跳地址（挂接后写入）
    };
    std::memcpy(code+2,&slot,8);
    std::memcpy(code+26,&timeOffset,4);
    std::memcpy(p,code,sizeof(code));
    FlushInstructionCache(GetCurrentProcess(),p,kFreezeStubSize);
    return p;
}

inline void SetFreezeStubTarget(void* stub,void* target) {
    const uint64_t t=reinterpret_cast<uint64_t>(target);
    std::memcpy(static_cast<uint8_t*>(stub)+kFreezeStubTargetOffset,&t,8);
    FlushInstructionCache(GetCurrentProcess(),stub,kFreezeStubSize);
}

// site 处是否为 call target（E8 rel32）。
inline bool CallTargets(uintptr_t site,uintptr_t target) {
    const auto* p=reinterpret_cast<const uint8_t*>(site);
    int32_t rel=0;
    std::memcpy(&rel,p+1,4);
    return p[0]==0xE8 && site+5+static_cast<int64_t>(rel)==target;
}

// 改写 site 处 E8 call 的位移指向 target；只能在游戏主线程（该调用不在执行中）调用。
inline bool PatchCallTarget(uintptr_t site,uintptr_t target) {
    const int64_t rel=static_cast<int64_t>(target)-static_cast<int64_t>(site+5);
    if(rel<INT32_MIN || rel>INT32_MAX) return false;
    DWORD old=0;
    if(!VirtualProtect(reinterpret_cast<void*>(site),5,PAGE_EXECUTE_READWRITE,&old)) return false;
    const int32_t r=static_cast<int32_t>(rel);
    std::memcpy(reinterpret_cast<void*>(site+1),&r,4);
    VirtualProtect(reinterpret_cast<void*>(site),5,old,&old);
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(site),5);
    return true;
}

}

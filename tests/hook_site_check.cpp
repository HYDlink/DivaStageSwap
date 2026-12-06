// 离线 Hook 点演练：把 DivaMegaMix.exe 以 DONT_RESOLVE_DLL_REFERENCES 映射进本进程（不执行其任何代码），
// 核对构建身份与 Hook 点字节，并在真实指令上完整演练 Detours 挂接/卸载事务（验证序言可被重定位）。
// 属于自动回归，不等于实机通过。用法：HookSiteCheck <DivaMegaMix.exe>
#include "native_layout.h"
#include <Windows.h>
#include <detours.h>
#include <cstdio>
#include <cstring>

namespace nl=diva::stageswap::native;

static void __fastcall DummyChangeField(uintptr_t,size_t,int64_t,int64_t) {}
static void __fastcall DummySetStageIndices(void*) {}
static void __fastcall DummyTaskStageClose() {}
static void __fastcall DummySetPvCut(int32_t) {}

static int Fail(const char* what) { std::printf("失败: %s\n",what); return 1; }

static bool Match(uintptr_t base,uintptr_t rva,const unsigned char* bytes,size_t n,const char* name) {
    const bool ok=std::memcmp(reinterpret_cast<const void*>(base+rva),bytes,n)==0;
    std::printf("%s 0x%llX 字节%s\n",name,static_cast<unsigned long long>(rva),ok?"一致":"不符");
    return ok;
}

int wmain(int argc,wchar_t** argv) {
    if(argc<2) { std::printf("用法: HookSiteCheck <DivaMegaMix.exe>\n"); return 2; }
    HMODULE m=LoadLibraryExW(argv[1],nullptr,DONT_RESOLVE_DLL_REFERENCES);
    if(!m) { std::printf("映射失败: %lu\n",GetLastError()); return 1; }
    const uintptr_t base=reinterpret_cast<uintptr_t>(m);
    std::printf("映射基址 0x%llX\n",static_cast<unsigned long long>(base));

    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
    std::printf("TimeDateStamp=%lu SizeOfImage=%lu\n",nt->FileHeader.TimeDateStamp,nt->OptionalHeader.SizeOfImage);
    if(nt->FileHeader.TimeDateStamp!=nl::build::kTimestamp || nt->OptionalHeader.SizeOfImage!=nl::build::kImageSize)
        return Fail("构建身份不符");

    const unsigned char cf[]={0x48,0x85,0xD2,0x0F,0x84};
    const unsigned char ssi[]={0x40,0x53,0x48,0x83,0xEC,0x20};
    const unsigned char tsc[]={0x48,0x83,0xEC,0x28,0xE8};
    const unsigned char pvc[]={0x8B,0xD1,0xE9};
    const unsigned char call[]={0xE8};
    bool ok=Match(base,nl::rva::kPvGameChangeField,cf,sizeof(cf),"change_field");
    ok&=Match(base,nl::rva::kTaskStageSetStageIndices,ssi,sizeof(ssi),"task_stage_set_stage_indices");
    ok&=Match(base,nl::rva::kTaskStageClose,tsc,sizeof(tsc),"task_stage_close");
    ok&=Match(base,nl::rva::kLightParamSetPvCut,pvc,sizeof(pvc),"set_pv_cut");
    ok&=Match(base,nl::rva::kTaskStageSetStageIndicesLoaderReturn-5,call,1,"加载调用点");
    // 调用点 rel32 必须正好指向 task_stage_set_stage_indices
    const auto rel=*reinterpret_cast<const int32_t*>(base+nl::rva::kTaskStageSetStageIndicesLoaderReturn-4);
    const bool callTarget=nl::rva::kTaskStageSetStageIndicesLoaderReturn+rel==nl::rva::kTaskStageSetStageIndices;
    std::printf("加载调用点目标%s\n",callTarget?"一致":"不符");
    ok&=callTarget;
    // change_field 中 set_pv_cut / get_stage_info 调用点
    auto callAt=[&](uintptr_t site,uintptr_t target,const char* name) {
        const bool good=*reinterpret_cast<const uint8_t*>(base+site)==0xE8
            && site+5+*reinterpret_cast<const int32_t*>(base+site+1)==target;
        std::printf("%s 调用点 0x%llX %s\n",name,static_cast<unsigned long long>(site),good?"一致":"不符");
        return good;
    };
    ok&=callAt(0x247E2F,nl::rva::kLightParamSetPvCut,"change_field→set_pv_cut");
    ok&=callAt(0x247DF6,nl::rva::kPvGameGetStageInfo,"change_field→get_stage_info");
    ok&=callAt(0x251022,nl::rva::kPvGameChangeField,"DSC→change_field");
    ok&=callAt(0x262110,nl::rva::kPvGameChangeField,"开场→change_field");
    // HRC 道具对象集循环读取 pv_game+0x2DB10；已加载舞台信息 +0x2DB28 来自 0x5C0CD0（不读 stage_indices）。
    {
        const unsigned char hrc[]={0x49,0x8B,0x4D,0x00,0x48,0x8B,0x99,0x10,0xDB,0x02,0x00};
        ok&=Match(base,0x25EDA9,hrc,sizeof(hrc),"HRC 循环读取 stage_indices");
        ok&=callAt(0x25EDC3,nl::rva::kStageDbGetName,"HRC 循环→get_stage_name");
        ok&=callAt(0x260924,0x5C0CD0,"已加载舞台信息←task_stage");
        const unsigned char infos[]={0x48,0x81,0xC3,0x28,0xDB,0x02,0x00};
        ok&=Match(base,0x26092F,infos,sizeof(infos),"+0x2DB28 赋值");
    }
    // 目标舞台常驻 Auth3D 加载/创建/卸载调用点与 pv_db_pv_field 偏移校验。
    {
        ok&=callAt(0x25D9DE,nl::rva::kAuth3dGetUidByName,"state6→auth3d_get_uid");
        ok&=callAt(0x25DB7B,nl::rva::kAuth3dGetCategoryByUid,"state6→auth3d_get_category");
        ok&=callAt(0x25F285,nl::rva::kAuth3dCategoryLoadReq,"state8→category_load_req");
        ok&=callAt(0x26071D,nl::rva::kAuth3dCategoryLoadIsDone,"wait→category_load_is_done");
        ok&=callAt(0x2410C1,nl::rva::kAuth3dCategoryFree,"unload→category_free");
        ok&=callAt(0x25F2F7,nl::rva::kAuth3dHandleCreate,"state8→Handle::create");
        ok&=callAt(0x260A28,nl::rva::kAuth3dHandleLoadReq,"state10→Handle::load_req");
        ok&=callAt(0x240FF4,nl::rva::kAuth3dHandleDestroy,"unload→Handle::destroy");
        ok&=callAt(0x25F321,nl::rva::kAuth3dHandleSetLooped,"state8→Handle::set_looped");
        ok&=callAt(0x25F32D,nl::rva::kAuth3dHandleSetPause,"state8→Handle::set_pause");
        ok&=callAt(0x240F41,nl::rva::kTaskStageClose,"unload→task_stage_close");
        const unsigned char fAuth[]={0x48,0x8B,0x77,0x10,0x4C,0x8B,0x7F,0x18};
        ok&=Match(base,0x25D8DA,fAuth,sizeof(fAuth),"pv_db_pv_field+0x10 auth_3d_list");
        const unsigned char fLight[]={0x48,0x8D,0x5F,0x58};
        ok&=Match(base,0x25DD78,fLight,sizeof(fLight),"pv_db_pv_field+0x58 light");
    }
    // 面板用到的只读入口：输入函数尾部特征、pv_db 获取器、语言目录调用点、难度查询步长。
    const unsigned char inputTail[]={0x49,0x8B,0x48,0x08,0x49,0x2B,0x08,0x48,0xF7,0xE9};
    ok&=Match(base,nl::rva::kGetInputState+25,inputTail,sizeof(inputTail),"GetInputState 尾部");
    {
        const auto* g=reinterpret_cast<const uint8_t*>(base+nl::rva::kGetPvDb);
        const bool lea=g[0]==0x48 && g[1]==0x8D && g[2]==0x05 && g[7]==0xC3
            && nl::rva::kGetPvDbLeaEnd+*reinterpret_cast<const int32_t*>(g+3)==nl::rva::kPvDb;
        std::printf("pv_db 获取器 %s\n",lea?"一致":"不符");
        ok&=lea;
    }
    ok&=callAt(nl::rva::kGetLanguageDirectoryCall,nl::rva::kGetLanguageDirectory,"语言目录调用点");
    {
        // 0x4BCA30：pv+0xB0+d*0x18 难度向量，元素 0x530，+4 版本。
        const unsigned char diff[]={0x48,0x63,0xC2,0x48,0x8D,0x14,0x40,0x48,0x8B,0x84,0xD1,0xB0,0x00,0x00,0x00};
        ok&=Match(base,0x4BCA30,diff,sizeof(diff),"难度查询");
        const unsigned char step[]={0x48,0x05,0x30,0x05,0x00,0x00};
        ok&=Match(base,0x4BCA56,step,sizeof(step),"难度元素步长 0x530");
    }
    if(!ok) return Fail("Hook 点字节或调用关系不符");

    PVOID cfp=reinterpret_cast<PVOID>(base+nl::rva::kPvGameChangeField);
    PVOID ssp=reinterpret_cast<PVOID>(base+nl::rva::kTaskStageSetStageIndices);
    PVOID tcp=reinterpret_cast<PVOID>(base+nl::rva::kTaskStageClose);
    PVOID pcp=reinterpret_cast<PVOID>(base+nl::rva::kLightParamSetPvCut);
    PVOID cfOrig=cfp, ssOrig=ssp, tcOrig=tcp, pcOrig=pcp;
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    LONG e1=DetourAttach(&cfOrig,reinterpret_cast<PVOID>(DummyChangeField));
    LONG e2=DetourAttach(&ssOrig,reinterpret_cast<PVOID>(DummySetStageIndices));
    LONG e3=DetourAttach(&tcOrig,reinterpret_cast<PVOID>(DummyTaskStageClose));
    LONG e4=DetourAttach(&pcOrig,reinterpret_cast<PVOID>(DummySetPvCut));
    LONG commit=DetourTransactionCommit();
    std::printf("DetourAttach=%ld/%ld/%ld/%ld 提交=%ld\n",e1,e2,e3,e4,commit);
    if(e1||e2||e3||e4||commit) return Fail("Detours 挂接失败");
    if(*reinterpret_cast<uint8_t*>(cfp)!=0xE9 || *reinterpret_cast<uint8_t*>(ssp)!=0xE9
       || *reinterpret_cast<uint8_t*>(tcp)!=0xE9 || *reinterpret_cast<uint8_t*>(pcp)!=0xE9)
        return Fail("挂接后入口不是 E9 跳转");
    // 跳板首字节应为原序言（set_pv_cut 的 mov edx,ecx；change_field 的 test rdx,rdx）
    if(std::memcmp(pcOrig,pvc,2)!=0 || std::memcmp(cfOrig,cf,3)!=0
       || std::memcmp(ssOrig,ssi,2)!=0 || std::memcmp(tcOrig,tsc,4)!=0)
        return Fail("跳板未保留原序言");
    std::printf("跳板已生成并保留原序言\n");

    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourDetach(&cfOrig,reinterpret_cast<PVOID>(DummyChangeField));
    DetourDetach(&ssOrig,reinterpret_cast<PVOID>(DummySetStageIndices));
    DetourDetach(&tcOrig,reinterpret_cast<PVOID>(DummyTaskStageClose));
    DetourDetach(&pcOrig,reinterpret_cast<PVOID>(DummySetPvCut));
    commit=DetourTransactionCommit();
    if(commit) return Fail("Detours 卸载失败");
    if(std::memcmp(cfp,cf,sizeof(cf))!=0 || std::memcmp(ssp,ssi,sizeof(ssi))!=0
       || std::memcmp(tcp,tsc,sizeof(tsc))!=0 || std::memcmp(pcp,pvc,sizeof(pvc))!=0)
        return Fail("卸载后原字节未恢复");
    std::printf("卸载后原字节已恢复\n演练通过\n");
    return 0;
}

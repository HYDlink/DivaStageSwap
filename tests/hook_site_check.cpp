// 离线 Hook 点演练：把 DivaMegaMix.exe 以 DONT_RESOLVE_DLL_REFERENCES 映射进本进程（不执行其任何代码），
// 核对构建身份与 Hook 点字节，并在真实指令上完整演练 Detours 挂接/卸载事务（验证序言可被重定位）。
// 属于自动回归，不等于实机通过。用法：HookSiteCheck <DivaMegaMix.exe>
#include "native_layout.h"
#include <Windows.h>
#include <detours.h>
#include "freeze_stub.h"
#include <cstdio>
#include <cstring>

namespace ss=diva::stageswap;
namespace nl=diva::stageswap::native;

static void __fastcall DummyChangeField(uintptr_t,size_t,int64_t,int64_t) {}
static void __fastcall DummySetStageIndices(void*) {}
static void __fastcall DummyTaskStageClose() {}
static void __fastcall DummySetPvCut(int32_t) {}
static void __fastcall DummySetGlow(uintptr_t) {}
static bool __fastcall DummyPostProcess(uintptr_t,bool,int32_t,float) { return true; }
static void __fastcall DummySetToneTrans(uintptr_t,const float*,const float*,int32_t) {}
static uintptr_t __fastcall DummyGetLightSet(int32_t) { return 0; }
static bool __fastcall DummyPvSelPs4(uintptr_t) { return false; }
static int g_otherCalls=0;
static uintptr_t g_otherPv=0;
static float g_otherDelta=0;
static int64_t __fastcall OtherModPvDataCtrl(uintptr_t pv,float delta,int64_t t,bool f) {
    ++g_otherCalls; g_otherPv=pv; g_otherDelta=delta; return t*2+(f?1:0);
}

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
    const unsigned char sg[]={0x48,0x83,0xEC,0x28,0x4C,0x8B,0xD1};
    const unsigned char pp[]={0x48,0x83,0xEC,0x28,0x41,0x8B,0xC8};
    const unsigned char stt[]={0x40,0x53,0xF3,0x0F,0x10,0x15};
    const unsigned char gls[]={0x48,0x63,0xC1,0x48,0x8D,0x0D};
    const unsigned char call[]={0xE8};
    bool ok=Match(base,nl::rva::kPvGameChangeField,cf,sizeof(cf),"change_field");
    ok&=Match(base,nl::rva::kTaskStageSetStageIndices,ssi,sizeof(ssi),"task_stage_set_stage_indices");
    ok&=Match(base,nl::rva::kTaskStageClose,tsc,sizeof(tsc),"task_stage_close");
    ok&=Match(base,nl::rva::kLightParamSetPvCut,pvc,sizeof(pvc),"set_pv_cut");
    ok&=Match(base,nl::rva::kLightParamSetGlow,sg,sizeof(sg),"set_glow");
    ok&=Match(base,nl::rva::kPvGameSetBloom,pp,sizeof(pp),"set_bloom");
    ok&=Match(base,nl::rva::kPvGameSetColorCorrection,pp,sizeof(pp),"set_color_correction");
    ok&=Match(base,nl::rva::kRenderSetToneTrans,stt,sizeof(stt),"set_tone_trans");
    ok&=Match(base,nl::rva::kGetLightSet,gls,sizeof(gls),"get_light_set");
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
    ok&=callAt(nl::rva::kRenderSetToneTransDscReturn-5,nl::rva::kRenderSetToneTrans,"DSC→TONE_TRANS");
    ok&=callAt(0x253D43,nl::rva::kPvGameSetBloom,"DSC→BLOOM");
    ok&=callAt(0x253D9D,nl::rva::kPvGameSetColorCorrection,"DSC→COLOR_COLLE");
    ok&=callAt(nl::rva::kDscLightPosReturn-5,nl::rva::kGetLightSet,"DSC→LIGHT_POS(get_light_set)");
    ok&=callAt(nl::rva::kDscCharaLightReturn-5,nl::rva::kGetLightSet,"DSC→CHARA_LIGHT(get_light_set)");
    ok&=callAt(nl::rva::kDscStageLightReturn-5,nl::rva::kGetLightSet,"DSC→STAGE_LIGHT(get_light_set)");
    // 二期播中热切：stage_info 系列函数序言，以及 change_field 内确有调用（扫描 change_field 舞台段）。
    {
        const unsigned char setStage[]={0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0xD9,0xE8};
        const unsigned char check[]={0x48,0x83,0xEC,0x28,0x8B,0x09,0xE8};
        const unsigned char display[]={0x40,0x53,0x48,0x83,0xEC,0x20,0x8B,0x09,0x0F,0xB6,0xDA,0xE8};
        const unsigned char jmp[]={0xE9};
        ok&=Match(base,nl::rva::kTaskStageInfoSetStage,setStage,sizeof(setStage),"task_stage_info::set_stage");
        ok&=Match(base,nl::rva::kTaskStageInfoCheck,check,sizeof(check),"task_stage_info::check");
        ok&=Match(base,nl::rva::kTaskStageInfoSetStageDisplay,display,sizeof(display),"task_stage_info::set_stage_display");
        ok&=Match(base,nl::rva::kTaskStageCurrentSetStageDisplay,jmp,1,"task_stage_current_set_stage_display 桩");
        ok&=Match(base,nl::rva::kPvGameGetStageInfo,jmp,1,"get_stage_info 桩");
        auto calledIn=[&](uintptr_t from,uintptr_t to,uintptr_t target,const char* name) {
            bool found=false;
            for(uintptr_t a=from;a+5<=to && !found;++a)
                found=*reinterpret_cast<const uint8_t*>(base+a)==0xE8 && a+5+*reinterpret_cast<const int32_t*>(base+a+1)==target;
            std::printf("change_field 内调用 %s %s\n",name,found?"存在":"缺失");
            return found;
        };
        ok&=calledIn(0x247DEB,0x247F00,nl::rva::kTaskStageInfoSetStage,"set_stage");
        ok&=calledIn(0x247DEB,0x247F00,nl::rva::kTaskStageInfoCheck,"check");
        ok&=calledIn(0x247DEB,0x247F00,nl::rva::kTaskStageInfoSetStageDisplay,"set_stage_display");
    }
    // 二期摄影棚批量渲染：pv_data::ctrl 序言与暂停门、TaskStage 布局（state +0x68、load_stage_indices +0xF98、槽 +0x70 步长 0x68）、音乐暂停。
    {
        const unsigned char pvd[]={0x40,0x53,0x55,0x41,0x54,0x41,0x57,0x48,0x81,0xEC,0x98,0x00,0x00,0x00};
        const unsigned char gate[]={0x48,0x8B,0x83,0x40,0xBF,0x02,0x00};
        const unsigned char gateCmp[]={0x44,0x38,0xA1,0xEA,0xDB,0x02,0x00};
        const unsigned char tsGet[]={0x40,0x53,0x48,0x83,0xEC,0x20,0x65,0x48,0x8B,0x04,0x25,0x58,0x00,0x00,0x00};
        const unsigned char loaded[]={0x48,0x8B,0x81,0xA0,0x0F,0x00,0x00,0x48,0x39,0x81,0x98,0x0F,0x00,0x00,0x75,0x09,0x83,0x79,0x68,0x06};
        const unsigned char info[]={0x48,0x83,0xEC,0x28,0x49,0x83,0xF8,0x25,0x73,0x36,0x4D,0x6B,0xC8,0x68};
        const unsigned char infoCounter[]={0x41,0x0F,0xB7,0x41,0x74};
        const unsigned char state6[]={0xC7,0x43,0x68,0x06,0x00,0x00,0x00};
        const unsigned char sget[]={0x83,0xF9,0x01,0x77};
        const unsigned char spause[]={0x88,0x91,0xD0,0x00,0x00,0x00,0xE9};
        ok&=Match(base,nl::rva::kPvDataCtrl,pvd,sizeof(pvd),"pv_data::ctrl");
        ok&=Match(base,nl::rva::kPvDataPauseGateReturn,gate,sizeof(gate),"pv_data::ctrl 暂停门返回 curr_time");
        ok&=Match(base,0x24EBF8,gateCmp,sizeof(gateCmp),"pv_data::ctrl 暂停门判断 +0x2DBEA");
        ok&=Match(base,nl::rva::kTaskStageGet,tsGet,sizeof(tsGet),"TaskStage 取实例");
        ok&=Match(base,0x1A558760,loaded,sizeof(loaded),"TaskStage 加载完成判断（+0xF98/+0xFA0/+0x68）");
        ok&=Match(base,0x5BFEF0,info,sizeof(info),"task_stage_info 构造（槽 +0x70，步长 0x68）");
        ok&=Match(base,0x5BFF12,infoCounter,sizeof(infoCounter),"task_stage_info load_counter（槽 +0x04）");
        ok&=Match(base,0x5C0296,state6,sizeof(state6),"TaskStage 加载完成写 state=6");
        ok&=Match(base,nl::rva::kSoundStreamGet,sget,sizeof(sget),"音乐流获取");
        ok&=Match(base,nl::rva::kSoundStreamSetPause,spause,sizeof(spause),"音乐流暂停");
        ok&=callAt(0x24254A,nl::rva::kSoundStreamSetPause,"原生暂停→音乐流暂停");
        ok&=callAt(0x242535,nl::rva::kSoundStreamGet,"原生暂停→音乐流获取");
        ok&=callAt(0x24253D,nl::rva::kSoundStreamIsPlaying,"原生暂停→音乐是否播放");
        // 摄影棚固定镜头与隐藏角色：UpdateCamera (0x2FA9F0)、CalcCameraMatrix (0x2FC3A0)、rob_chara::set_disp_flag (0x4E3890)。
        const unsigned char updCam[]={0x48,0x8B,0xC4,0x55,0x48,0x8D,0x68,0xE8,0x48,0x81,0xEC,0x10,0x01,0x00,0x00};
        const unsigned char calcCam[]={0x48,0x8B,0xC4,0x48,0x81,0xEC,0xE8,0x00,0x00,0x00,0x80,0x3D,0x27,0xF2,0x92,0x0C,0x00};
        const unsigned char dispFlag[]={0x48,0x83,0xEC,0x28,0x80,0xA1,0x40,0x04,0x00,0x00,0xFE};
        const unsigned char lightCtrl[]={0x48,0x83,0xEC,0x38,0x4C,0x8B,0xC9,0x33,0xC9,0xE8,0xC2,0xFB,0x15,0x00};
        ok&=Match(base,nl::rva::kUpdateCamera,updCam,sizeof(updCam),"UpdateCamera");
        ok&=Match(base,nl::rva::kCalcCameraMatrix,calcCam,sizeof(calcCam),"CalcCameraMatrix");
        ok&=Match(base,nl::rva::kRobCharaSetDispFlag,dispFlag,sizeof(dispFlag),"rob_chara::set_disp_flag");
        ok&=Match(base,nl::rva::kAuth3dLightCtrl,lightCtrl,sizeof(lightCtrl),"Auth3d::Light::ctrl");
    }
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
        // 携带 Auth3D 显隐与运动防瞬移修补所需偏移特征
        const unsigned char a3dSlots[]={0x48,0x69,0xC8,0x90,0x0C,0x00,0x00,0x48,0x8D,0x05,0x92,0xAA,0x1C,0x01};
        const unsigned char a3dLoadState[]={0x41,0x83,0xBE,0x70,0x0C,0x00,0x00,0x02};
        const unsigned char a3dObjEnd[]={0x4C,0x8B,0x89,0x58,0x0B,0x00,0x00};
        const unsigned char a3dObjStride[]={0x48,0x05,0x40,0x0C,0x00,0x00};
        const unsigned char a3dRotFc[]={0x48,0x8D,0x8F,0x18,0x01,0x00,0x00};
        const unsigned char a3dTransFc[]={0x48,0x8D,0x8F,0xF0,0x01,0x00,0x00};
        const unsigned char a3dVisFc[]={0x48,0x8D,0x8F,0xC8,0x02,0x00,0x00};
        const unsigned char a3dVisBool[]={0x88,0x87,0x34,0x03,0x00,0x00};
        const unsigned char a3dFcVal[]={0xF3,0x0F,0x10,0x43,0x04};
        const unsigned char a3dFcEpPost[]={0x8B,0x4B,0x10};
        const unsigned char a3dFcValDelta[]={0xF3,0x0F,0x59,0x73,0x18};
        const unsigned char a3dFcKeyCnt[]={0x48,0x8B,0x73,0x38};
        const unsigned char a3dFcKeyPtr[]={0x48,0x8B,0x7B,0x40};
        const unsigned char a3dUidName[]={0x49,0x8D,0xBE,0x18,0x0B,0x00,0x00};
        ok&=Match(base,0x2E16E8,a3dSlots,sizeof(a3dSlots),"Auth3d 场景数组 0x14AC188 步长 0xC90");
        ok&=Match(base,0x2E0192,a3dLoadState,sizeof(a3dLoadState),"Auth3d Scene+0xC70 load_state");
        ok&=Match(base,0x2DCC3A,a3dObjEnd,sizeof(a3dObjEnd),"Auth3d Scene+0xB58 object_holder");
        ok&=Match(base,0x2DCC51,a3dObjStride,sizeof(a3dObjStride),"Auth3d Object 步长 0xC40");
        ok&=Match(base,0x2CF3DD,a3dRotFc,sizeof(a3dRotFc),"Auth3d Object+0x118 fcurve_rotation");
        ok&=Match(base,0x2CF431,a3dTransFc,sizeof(a3dTransFc),"Auth3d Object+0x1F0 fcurve_translation");
        ok&=Match(base,0x2CF485,a3dVisFc,sizeof(a3dVisFc),"Auth3d Object+0x2C8 fcurve_visibility");
        ok&=Match(base,0x2CF4B0,a3dVisBool,sizeof(a3dVisBool),"Auth3d Object+0x334 visibility");
        ok&=Match(base,0x2CD79F,a3dFcVal,sizeof(a3dFcVal),"Auth3d Fcurve+0x04 static_value");
        ok&=Match(base,0x2CD6EC,a3dFcEpPost,sizeof(a3dFcEpPost),"Auth3d Fcurve+0x10 ep_type_post");
        ok&=Match(base,0x2CD74D,a3dFcValDelta,sizeof(a3dFcValDelta),"Auth3d Fcurve+0x18 value_delta");
        ok&=Match(base,0x2CD5CD,a3dFcKeyCnt,sizeof(a3dFcKeyCnt),"Auth3d Fcurve+0x38 key_count");
        ok&=Match(base,0x2CD5E2,a3dFcKeyPtr,sizeof(a3dFcKeyPtr),"Auth3d Fcurve+0x40 key_ptr");
        ok&=Match(base,0x2D97BF,a3dUidName,sizeof(a3dUidName),"Auth3d Object+0xB18 uid_name");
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
    PVOID sgp=reinterpret_cast<PVOID>(base+nl::rva::kLightParamSetGlow);
    PVOID blp=reinterpret_cast<PVOID>(base+nl::rva::kPvGameSetBloom);
    PVOID ccp=reinterpret_cast<PVOID>(base+nl::rva::kPvGameSetColorCorrection);
    PVOID ttp=reinterpret_cast<PVOID>(base+nl::rva::kRenderSetToneTrans);
    PVOID lsp=reinterpret_cast<PVOID>(base+nl::rva::kGetLightSet);
    PVOID cfOrig=cfp, ssOrig=ssp, tcOrig=tcp, pcOrig=pcp, sgOrig=sgp, blOrig=blp, ccOrig=ccp, ttOrig=ttp, lsOrig=lsp;
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    LONG e1=DetourAttach(&cfOrig,reinterpret_cast<PVOID>(DummyChangeField));
    LONG e2=DetourAttach(&ssOrig,reinterpret_cast<PVOID>(DummySetStageIndices));
    LONG e3=DetourAttach(&tcOrig,reinterpret_cast<PVOID>(DummyTaskStageClose));
    LONG e4=DetourAttach(&pcOrig,reinterpret_cast<PVOID>(DummySetPvCut));
    LONG e5=DetourAttach(&sgOrig,reinterpret_cast<PVOID>(DummySetGlow));
    LONG e6=DetourAttach(&blOrig,reinterpret_cast<PVOID>(DummyPostProcess));
    LONG e7=DetourAttach(&ccOrig,reinterpret_cast<PVOID>(DummyPostProcess));
    LONG e8=DetourAttach(&ttOrig,reinterpret_cast<PVOID>(DummySetToneTrans));
    LONG e9=DetourAttach(&lsOrig,reinterpret_cast<PVOID>(DummyGetLightSet));
    LONG commit=DetourTransactionCommit();
    std::printf("DetourAttach=%ld/%ld/%ld/%ld/%ld/%ld/%ld/%ld/%ld 提交=%ld\n",e1,e2,e3,e4,e5,e6,e7,e8,e9,commit);
    if(e1||e2||e3||e4||e5||e6||e7||e8||e9||commit) return Fail("Detours 挂接失败");
    if(*reinterpret_cast<uint8_t*>(cfp)!=0xE9 || *reinterpret_cast<uint8_t*>(ssp)!=0xE9
       || *reinterpret_cast<uint8_t*>(tcp)!=0xE9 || *reinterpret_cast<uint8_t*>(pcp)!=0xE9
       || *reinterpret_cast<uint8_t*>(sgp)!=0xE9 || *reinterpret_cast<uint8_t*>(blp)!=0xE9
       || *reinterpret_cast<uint8_t*>(ccp)!=0xE9 || *reinterpret_cast<uint8_t*>(ttp)!=0xE9
       || *reinterpret_cast<uint8_t*>(lsp)!=0xE9)
        return Fail("挂接后入口不是 E9 跳转");
    // 跳板首字节应为原序言（set_pv_cut 的 mov edx,ecx；change_field 的 test rdx,rdx）
    if(std::memcmp(pcOrig,pvc,2)!=0 || std::memcmp(cfOrig,cf,3)!=0
       || std::memcmp(ssOrig,ssi,2)!=0 || std::memcmp(tcOrig,tsc,4)!=0
       || std::memcmp(sgOrig,sg,4)!=0 || std::memcmp(blOrig,pp,4)!=0
       || std::memcmp(ccOrig,pp,4)!=0 || std::memcmp(ttOrig,stt,2)!=0
       || std::memcmp(lsOrig,gls,3)!=0)
        return Fail("跳板未保留原序言");
    std::printf("跳板已生成并保留原序言\n");

    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourDetach(&cfOrig,reinterpret_cast<PVOID>(DummyChangeField));
    DetourDetach(&ssOrig,reinterpret_cast<PVOID>(DummySetStageIndices));
    DetourDetach(&tcOrig,reinterpret_cast<PVOID>(DummyTaskStageClose));
    DetourDetach(&pcOrig,reinterpret_cast<PVOID>(DummySetPvCut));
    DetourDetach(&sgOrig,reinterpret_cast<PVOID>(DummySetGlow));
    DetourDetach(&blOrig,reinterpret_cast<PVOID>(DummyPostProcess));
    DetourDetach(&ccOrig,reinterpret_cast<PVOID>(DummyPostProcess));
    DetourDetach(&ttOrig,reinterpret_cast<PVOID>(DummySetToneTrans));
    DetourDetach(&lsOrig,reinterpret_cast<PVOID>(DummyGetLightSet));
    commit=DetourTransactionCommit();
    if(commit) return Fail("Detours 卸载失败");
    if(std::memcmp(cfp,cf,sizeof(cf))!=0 || std::memcmp(ssp,ssi,sizeof(ssi))!=0
       || std::memcmp(tcp,tsc,sizeof(tsc))!=0 || std::memcmp(pcp,pvc,sizeof(pvc))!=0
       || std::memcmp(sgp,sg,sizeof(sg))!=0 || std::memcmp(blp,pp,sizeof(pp))!=0
       || std::memcmp(ccp,pp,sizeof(pp))!=0 || std::memcmp(ttp,stt,sizeof(stt))!=0
       || std::memcmp(lsp,gls,sizeof(gls))!=0)
        return Fail("卸载后原字节未恢复");
    std::printf("卸载后原字节已恢复\n");
    {
        // 摄影棚定格演练：模拟 XSongPack.dll 先用 Detours 挂 pv_data::ctrl；定格桩分配在游戏附近，
        // 不挂函数入口，只临时改写 call 0x24EB50。调用放在工作线程里，卡住即判失败（不会拖住 CTest）。
        const unsigned char pvd[]={0x40,0x53,0x55,0x41,0x54,0x41,0x57,0x48,0x81,0xEC,0x98,0x00,0x00,0x00};
        const uintptr_t fn=base+nl::rva::kPvDataCtrl;
        for(const uintptr_t site:nl::rva::kPvDataCtrlCallSites)
            ok&=callAt(site,nl::rva::kPvDataCtrl,"pv_game→pv_data::ctrl 调用点");
        if(!ok) return Fail("pv_data::ctrl 调用点不符");
        PVOID otherOrig=reinterpret_cast<PVOID>(fn);
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        if(DetourAttach(&otherOrig,reinterpret_cast<PVOID>(OtherModPvDataCtrl)) || DetourTransactionCommit()) return Fail("模拟其他 Mod 挂接失败");
        static uintptr_t frozen=0;
        void* stub=ss::BuildFreezeStub(&frozen,static_cast<int32_t>(nl::pv_data::kCurrTime),fn);
        if(!stub) return Fail("无法在游戏附近分配定格桩");
        ss::SetFreezeStubTarget(stub,reinterpret_cast<void*>(fn));
        static int64_t results[3]{};
        static void* stubForThread=nullptr;
        stubForThread=stub;
        alignas(16) static uint8_t fakePvData[0x2BF48]{};
        *reinterpret_cast<int64_t*>(fakePvData+nl::pv_data::kCurrTime)=777;
        static uintptr_t fake=0;
        fake=reinterpret_cast<uintptr_t>(fakePvData);
        HANDLE worker=CreateThread(nullptr,0,[](LPVOID) -> DWORD {
            using Fn=int64_t(__fastcall*)(uintptr_t,float,int64_t,bool);
            const auto call=reinterpret_cast<Fn>(stubForThread);
            results[0]=call(fake,0.5f,100,true);    // 未定格：经 0x24EB50 的 E9 透传到“其他 Mod”
            frozen=fake;
            results[1]=call(fake,0.5f,100,true);    // 定格：返回 [pv_data+0x2BF40]
            results[2]=call(fake+8,0.25f,50,false); // 其他 pv_data：照常透传
            frozen=0;
            return 0;
        },nullptr,0,nullptr);
        if(!worker || WaitForSingleObject(worker,3000)!=WAIT_OBJECT_0) {
            std::printf("定格桩调用超时（疑似死循环）\n");
            std::fflush(stdout);
            TerminateProcess(GetCurrentProcess(),3);
        }
        CloseHandle(worker);
        const bool passOk=results[0]==201 && g_otherCalls==2 && g_otherDelta==0.25f;
        const bool freezeOk=results[1]==777 && results[2]==100;
        std::printf("定格桩：透传=%s 定格=%s（%lld/%lld/%lld）\n",passOk?"一致":"不符",freezeOk?"一致":"不符",
                    (long long)results[0],(long long)results[1],(long long)results[2]);
        // 调用点改写与恢复
        const uintptr_t site=base+nl::rva::kPvDataCtrlCallSites[1];
        unsigned char before[5];
        std::memcpy(before,reinterpret_cast<void*>(site),5);
        const bool patchOk=ss::PatchCallTarget(site,reinterpret_cast<uintptr_t>(stub)) && ss::CallTargets(site,reinterpret_cast<uintptr_t>(stub))
            && ss::PatchCallTarget(site,fn) && std::memcmp(before,reinterpret_cast<void*>(site),5)==0;
        std::printf("调用点改写/恢复：%s\n",patchOk?"一致":"不符");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&otherOrig,reinterpret_cast<PVOID>(OtherModPvDataCtrl));
        if(DetourTransactionCommit() || std::memcmp(reinterpret_cast<void*>(fn),pvd,sizeof(pvd))!=0) return Fail("模拟其他 Mod 卸载失败");
        if(!passOk || !freezeOk || !patchOk) return Fail("定格桩行为不符");
        std::printf("摄影棚定格演练通过\n");
    }
    // PS4 Future Tone UI（PVselPS4）入口字节与 Detours 挂接/卸载离线演练
    {
        const unsigned char ps4Ctrl[]={0x48,0x8B,0xC4,0x48,0x89,0x58,0x10,0x48,0x89,0x70,0x18};
        const unsigned char ps4Dest[]={0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57};
        const unsigned char ps4Pl[]={0x48,0x83,0x3D,0x88,0x5C,0x9E,0x0C,0x00,0x0F,0x95,0xC0,0xC3};
        const unsigned char ps4Sv[]={0x0F,0xB6,0x05,0xD9,0xFC,0xB6,0x00,0xC3};
        ok&=Match(base,nl::rva::kPvSelPs4Ctrl,ps4Ctrl,sizeof(ps4Ctrl),"PVselPS4Ctrl");
        ok&=Match(base,nl::rva::kPvSelPs4Dest,ps4Dest,sizeof(ps4Dest),"PVselPS4Dest");
        ok&=Match(base,nl::rva::kPvSelPs4IsPlaylist,ps4Pl,sizeof(ps4Pl),"PVselPS4 IsPlaylistMode");
        ok&=Match(base,nl::rva::kPvSelPs4IsSurvival,ps4Sv,sizeof(ps4Sv),"PVselPS4 IsSurvivalMode");
        if(!ok) return Fail("PVselPS4 入口字节不符");
        void* ctrlPtr=reinterpret_cast<void*>(base+nl::rva::kPvSelPs4Ctrl);
        void* destPtr=reinterpret_cast<void*>(base+nl::rva::kPvSelPs4Dest);
        PVOID ctrlOrig=ctrlPtr,destOrig=destPtr;
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        if(DetourAttach(&ctrlOrig,reinterpret_cast<PVOID>(DummyPvSelPs4))
           || DetourAttach(&destOrig,reinterpret_cast<PVOID>(DummyPvSelPs4))
           || DetourTransactionCommit()) return Fail("PVselPS4 Detours 挂接失败");
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&ctrlOrig,reinterpret_cast<PVOID>(DummyPvSelPs4));
        DetourDetach(&destOrig,reinterpret_cast<PVOID>(DummyPvSelPs4));
        if(DetourTransactionCommit()
           || std::memcmp(ctrlPtr,ps4Ctrl,sizeof(ps4Ctrl))!=0
           || std::memcmp(destPtr,ps4Dest,sizeof(ps4Dest))!=0) return Fail("PVselPS4 Detours 卸载或字节恢复失败");
        std::printf("PVselPS4 Detours 演练通过\n");
    }
    std::printf("演练通过\n");
    return ok?0:1;
}

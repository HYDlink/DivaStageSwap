#include "native_hooks.h"
#include "auth3d_adapter.h"
#include "auth3d_runtime_patch.h"
#include "freeze_stub.h"
#include "native_layout.h"
#include "utf8_util.h"
#include <Windows.h>
#include <detours.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

#pragma intrinsic(_ReturnAddress)

namespace diva::stageswap {
namespace {
namespace nl=native;

struct RawVecI32 {
    int32_t* first;
    int32_t* last;
    int32_t* end;
};

using ChangeFieldFn=void(__fastcall*)(uintptr_t pvGame,size_t field,int64_t dscTime,int64_t currTime);
using SetStageIndicesFn=void(__fastcall*)(RawVecI32* indices);
using TaskStageCloseFn=void(__fastcall*)();
using SetPvCutFn=void(__fastcall*)(int32_t cut);
using SetGlowFn=void(__fastcall*)(uintptr_t glow);
using GetRenderFn=uintptr_t(__fastcall*)();
using RenderSetFloatFn=void(__fastcall*)(uintptr_t render,float value);
using RenderSetIntFn=void(__fastcall*)(uintptr_t render,int32_t value);
using RenderSetVec3Fn=void(__fastcall*)(uintptr_t render,const float* vec3);
using RenderSetToneTransFn=void(__fastcall*)(uintptr_t render,const float* start,const float* end,int32_t idx);
using PvPostProcessFn=bool(__fastcall*)(uintptr_t pvGame,bool set,int32_t id,float duration);
using GetLightSetFn=uintptr_t(__fastcall*)(int32_t index);
using GetStageNameFn=const char*(__fastcall*)(int32_t index);
using GetStageCountFn=int32_t(__fastcall*)();
using Auth3dNameFn=const char*(__fastcall*)(int32_t uid);
using Auth3dGetUidFn=int32_t(__fastcall*)(const char* name);
using Auth3dCatLoadFn=void(__fastcall*)(const char* category,const char* dir);
using Auth3dCatDoneFn=bool(__fastcall*)(const char* category);
using Auth3dCatFreeFn=void(__fastcall*)(const char* category);
using HandleCreateFn=int32_t*(__fastcall*)(int32_t* out,int32_t uid);
using HandleDestroyFn=void(__fastcall*)(int32_t* handle);
using HandleBoolFn=bool(__fastcall*)(const int32_t* handle);
using HandleUidFn=int32_t(__fastcall*)(const int32_t* handle);
using HandleSetFn=void(__fastcall*)(int32_t* handle,bool value);
using HandleSetFloatFn=void(__fastcall*)(int32_t* handle,float value);
using InputFn=void*(__fastcall*)(int32_t player);
using GetStageInfoFn=void*(__fastcall*)(uintptr_t pvGame,uint32_t* out,int32_t stageIndex);
using StageInfoSetFn=void(__fastcall*)(const uint32_t* info);
using StageInfoCheckFn=bool(__fastcall*)(const uint32_t* info);
using StageInfoDisplayFn=void(__fastcall*)(const uint32_t* info,bool display);
using CurrentStageDisplayFn=void(__fastcall*)(bool display);
using PvDataCtrlFn=int64_t(__fastcall*)(uintptr_t pvData,float delta,int64_t currTime,bool flag);
using TaskStageGetFn=uintptr_t(__fastcall*)();
using SoundStreamGetFn=uintptr_t(__fastcall*)(int32_t index);
using SoundStreamIsPlayingFn=bool(__fastcall*)(uintptr_t stream);
using SoundStreamSetPauseFn=void(__fastcall*)(uintptr_t stream,bool pause);
using UpdateCameraFn=void(__fastcall*)(uintptr_t a1,float a2,float a3);
using CalcCameraMatrixFn=void(__fastcall*)();
using RobCharaSetDispFn=void(__fastcall*)(uintptr_t robChara,uint8_t visible);
using Auth3dLightCtrlFn=void(__fastcall*)(uintptr_t light);
using PvSelPs4BoolFn=bool(__fastcall*)(uintptr_t sel);
using BoolNoArgFn=bool(__fastcall*)();


// 目标舞台自带的常驻场景/灯光 Auth3D（解决地板/天空/主光源缺失）；每个携带目标一项。
struct TargetAuth {
    int32_t stage=-1;
    std::string name;
    std::vector<int32_t> uids;
    std::vector<int32_t> handles;
    std::vector<uint8_t> patched; // 与 handles 对齐：场景 load_state==2 后一次性修补显隐曲线
    bool created=false;
    bool active=false;
};

// 当前 PV 的轻量跟踪（与是否替换无关；缩略图采集与热切面板使用）。
struct PvTracker {
    uintptr_t pvGame=0;
    int32_t pvId=0;
    bool loaded=false;
    bool started=false;
    int32_t displayedStage=-1;
    uint64_t shownTick=0;
};

struct Session {
    bool active=false;
    uintptr_t pvGame=0;
    int32_t pvId=0;
    int32_t target=-1;
    std::string targetName;
    LightingMode lighting=LightingMode::Target;
    bool hideScene=true;
    bool hideLight=true;
    bool hideEffects=true;
    bool keepItems=true;
    std::vector<int32_t> taskStageIndices; // 传给 TaskStage 的预加载舞台列表（含热切候选）
    std::vector<int32_t> hrcIndices;       // 不保留原曲道具时写回 pv_game.stage_indices 的列表（不含热切候选）
    std::vector<uint8_t> fieldReplaced;
    std::unordered_map<int32_t,bool> sceneCache; // auth3d uid -> 是否场景 Auth3D
    std::vector<std::string> targetCategories;   // 为携带目标舞台 Auth3D 申请的分类（退出时逐个释放）
    std::vector<TargetAuth> targetAuth;
    // 播中热切
    std::vector<int32_t> originalStages;   // 原曲每场舞台
    std::vector<int32_t> plannedStages;    // 播前计划后的每场舞台
    std::vector<uint8_t> plannedReplaced;
    std::vector<int32_t> originalLoad;     // 原曲预加载列表
    std::vector<int32_t> loadedStages;     // 实际提交 TaskStage 的列表
    std::vector<int32_t> pool;             // 额外预加载的热切候选
    int32_t hotStage=-1;
    int32_t currentDisplayStage=-1;
    std::vector<int32_t*> hiddenCurrent;   // 当前场被本 Mod 隐藏的原曲 Auth3D（热切回原舞台时重新显示）
    bool lastFieldKnown=false;
    bool lastFieldReplaced=false;
    bool currentFieldReplaced=false;
    size_t hiddenScene=0;
    size_t hiddenLight=0;
    size_t hiddenEffects=0;
    size_t skippedPvCut=0;
    size_t resetGlow=0;
    size_t skippedDscBloom=0;
    size_t skippedDscColorColle=0;
    size_t skippedDscToneTrans=0;
    size_t skippedDscLight=0;
};

struct State {
    fs::path home;
    fs::path settingsPath;
    fs::path cloudPath;
    fs::file_time_type settingsTime{};
    fs::file_time_type cloudTime{};
    bool cloudMigrated=false;
    SwapSettings settings;
    std::mutex settingsMutex;
    LogFn log;
    uintptr_t base=0;
    RuntimeStatus status;
    Session session;

    ChangeFieldFn originalChangeField=nullptr;
    SetStageIndicesFn originalSetStageIndices=nullptr;
    TaskStageCloseFn originalTaskStageClose=nullptr;
    SetPvCutFn originalSetPvCut=nullptr;
    SetGlowFn originalSetGlow=nullptr;
    GetRenderFn getRender=nullptr;
    RenderSetFloatFn renderSetExposure=nullptr;
    RenderSetFloatFn renderSetGamma=nullptr;
    RenderSetIntFn renderSetSaturatePower=nullptr;
    RenderSetVec3Fn renderSetFlareCoef=nullptr;
    RenderSetVec3Fn renderSetSigma=nullptr;
    RenderSetVec3Fn renderSetIntensity=nullptr;
    RenderSetToneTransFn originalSetToneTrans=nullptr;
    PvPostProcessFn originalSetBloom=nullptr;
    PvPostProcessFn originalSetColorCorrection=nullptr;
    GetLightSetFn originalGetLightSet=nullptr;
    GetStageNameFn getStageName=nullptr;
    GetStageCountFn getStageCount=nullptr;
    Auth3dNameFn auth3dName=nullptr;
    Auth3dNameFn auth3dCategory=nullptr;
    Auth3dGetUidFn auth3dGetUid=nullptr;
    Auth3dCatLoadFn auth3dCatLoad=nullptr;
    Auth3dCatDoneFn auth3dCatDone=nullptr;
    Auth3dCatFreeFn auth3dCatFree=nullptr;
    HandleCreateFn handleCreate=nullptr;
    HandleDestroyFn handleDestroy=nullptr;
    HandleDestroyFn handleLoadReq=nullptr;
    HandleBoolFn handleIsValid=nullptr;
    HandleUidFn handleGetUid=nullptr;
    HandleSetFloatFn handleSetFrameReq=nullptr;
    HandleSetFloatFn handleSetFrameMax=nullptr;
    HandleSetFn handleSetPause=nullptr;
    HandleSetFn handleSetEnabled=nullptr;
    HandleSetFn handleSetLooped=nullptr;
    HandleSetFn handleSetVisible=nullptr;
    InputFn originalInput=nullptr;
    GetStageInfoFn getStageInfo=nullptr;
    StageInfoSetFn stageInfoSetStage=nullptr;
    StageInfoCheckFn stageInfoCheck=nullptr;
    StageInfoDisplayFn stageInfoSetDisplay=nullptr;
    CurrentStageDisplayFn currentSetStageDisplay=nullptr;
    bool hotSwitchSupported=false;

    PvTracker pv;
    std::mutex hotMutex;
    int32_t hotRequest=-2; // -2 表示没有请求
    // 摄影棚批量渲染
    PvDataCtrlFn originalPvDataCtrl=nullptr;
    void* freezeStub=nullptr;          // pv_data::ctrl 前置桩（freeze_stub.h）
    uintptr_t freezePvData=0;          // 非 0：定格该 pv_data（pv_game+0xC8）
    bool freezeSitePatched[std::size(nl::rva::kPvDataCtrlCallSites)]{};
    TaskStageGetFn taskStageGet=nullptr;
    SoundStreamGetFn soundGet=nullptr;
    SoundStreamIsPlayingFn soundIsPlaying=nullptr;
    SoundStreamSetPauseFn soundSetPause=nullptr;
    UpdateCameraFn originalUpdateCamera=nullptr;
    CalcCameraMatrixFn calcCameraMatrix=nullptr;
    RobCharaSetDispFn robCharaSetDisp=nullptr;
    Auth3dLightCtrlFn originalAuth3dLightCtrl=nullptr;
    bool auth3dVisPatchSupported=false;
    bool studioSupported=false;
    bool studioCameraSupported=false;
    bool studioCharaHideSupported=false;
    std::atomic<bool> studioCameraOverride{false};
    std::function<std::vector<std::string>()> studioProvider;
    std::function<StudioCapture(const std::string&)> studioStatus;

    // PS4 Future Tone UI（PVselPS4）实例捕获与状态诊断
    PvSelPs4BoolFn originalPvSelPs4Ctrl=nullptr;
    PvSelPs4BoolFn originalPvSelPs4Dest=nullptr;
    BoolNoArgFn ps4IsPlaylist=nullptr;
    BoolNoArgFn ps4IsSurvival=nullptr;
    std::atomic<uintptr_t> activePvSelPs4{0};
    std::atomic<uint64_t> lastPvSelPs4Tick{0};
    bool pvSelPs4Hooked=false;

    std::atomic<bool> inputCapture{false};
    std::mutex lastMutex;
    LastSwap last;
};

State& S() {
    static State state;
    return state;
}

void Log(const std::string& text) {
    if(S().log) S().log(text);
}

template<class T> T At(uintptr_t address) { return *reinterpret_cast<T*>(address); }

template<class T> bool ReadMemSafe(uintptr_t address,T& out) {
    if(!address) return false;
    SIZE_T got=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),&out,sizeof(T),&got) && got==sizeof(T);
}

bool CallBoolSafe(BoolNoArgFn fn) {
    if(!fn) return false;
    __try { return fn(); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool IsFutureToneModeImpl(uintptr_t base) {
    uint8_t flag=0;
    return base && ReadMemSafe(base+nl::rva::kFutureToneMode,flag) && flag!=0;
}

// FT UI 运行期诊断：仅当关键状态字段变化时输出单行中文日志，用于一次性实机核对 +0x68/+0x6C/sort_indices/ModeInfo。
struct FtSelTraceKey {
    bool valid=false;
    int32_t mode=0,subCur=0,subNext=0,subProc=0;
    int32_t s68=0,s6C=0,opt78=0,pv=0,altPv=0;
    int32_t sortMode=0,allIdx=0,sortDir=0,diff=0,ed=0;
    int32_t sortIdx[4]{};
    intptr_t curIdxOff=-1;
    bool playlist=false,survival=false;
    bool operator==(const FtSelTraceKey& o) const {
        return valid==o.valid && mode==o.mode && subCur==o.subCur && subNext==o.subNext && subProc==o.subProc
            && s68==o.s68 && s6C==o.s6C && opt78==o.opt78 && pv==o.pv && altPv==o.altPv
            && sortMode==o.sortMode && allIdx==o.allIdx && sortDir==o.sortDir && diff==o.diff && ed==o.ed
            && curIdxOff==o.curIdxOff && playlist==o.playlist && survival==o.survival
            && std::memcmp(sortIdx,o.sortIdx,sizeof(sortIdx))==0;
    }
};

void LogFtUiSelIfChanged(uintptr_t base,uintptr_t sel) {
    if(!IsFutureToneModeImpl(base) || !sel) return;
    static FtSelTraceKey last{};
    static int loggedCount=0;
    if(loggedCount>=200) return;
    FtSelTraceKey k;
    k.valid=true;
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kCurrent,k.mode);
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kSubCurrent,k.subCur);
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kSubNext,k.subNext);
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kSubProc,k.subProc);
    ReadMemSafe(sel+nl::pv_sel_ps4::kConfirmState,k.s68);
    ReadMemSafe(sel+nl::pv_sel_ps4::kState,k.s6C);
    ReadMemSafe(sel+nl::pv_sel_ps4::kConfirmOption,k.opt78);
    ReadMemSafe(sel+nl::pv_sel_ps4::kPvId,k.pv);
    ReadMemSafe(sel+nl::pv_sel_ps4::kAltPvId,k.altPv);
    ReadMemSafe(sel+nl::pv_sel_ps4::kSortMode,k.sortMode);
    ReadMemSafe(sel+nl::pv_sel_ps4::kAllSortIndex,k.allIdx);
    uintptr_t curPtr=0;
    if(ReadMemSafe(sel+nl::pv_sel_ps4::kCurSortIndex,curPtr) && curPtr>=sel && curPtr-sel<0x100000)
        k.curIdxOff=static_cast<intptr_t>(curPtr-sel);
    ReadMemSafe(sel+nl::pv_sel_ps4::kSortIndices,k.sortIdx);
    ReadMemSafe(sel+nl::pv_sel_ps4::kSortChangeDir,k.sortDir);
    ReadMemSafe(sel+nl::pv_sel_ps4::kDifficulty,k.diff);
    ReadMemSafe(sel+nl::pv_sel_ps4::kEdition,k.ed);
    k.playlist=CallBoolSafe(S().ps4IsPlaylist);
    k.survival=CallBoolSafe(S().ps4IsSurvival);
    if(k==last) return;
    last=k;
    ++loggedCount;
    char buf[384]{};
    std::snprintf(buf,sizeof(buf),
        "[FT UI] 选曲跳变 mode=%d sub=%d/%d(proc=%d) s68=%d s6C=%d opt78=%d pv=%d altPv=%d sortMode=%d curIdxOff=0x%llX allIdx=%d sortIdx=[%d,%d,%d,%d] sortDir=%d diff=%d ed=%d playlist=%d survival=%d",
        k.mode,k.subCur,k.subNext,k.subProc,k.s68,k.s6C,k.opt78,k.pv,k.altPv,k.sortMode,
        static_cast<unsigned long long>(k.curIdxOff>=0?k.curIdxOff:0),k.allIdx,
        k.sortIdx[0],k.sortIdx[1],k.sortIdx[2],k.sortIdx[3],k.sortDir,k.diff,k.ed,
        k.playlist?1:0,k.survival?1:0);
    Log(buf);
}

void LogFtUiOuterIfChanged(uintptr_t base) {
    if(!IsFutureToneModeImpl(base)) return;
    struct OuterKey {
        bool valid=false;
        int32_t mode=0,modeProc=0,subCur=0,subNext=0,subProc=0;
        bool hasCust=false,hasPs4=false,playlist=false,survival=false;
        bool operator==(const OuterKey& o) const {
            return valid==o.valid && mode==o.mode && modeProc==o.modeProc && subCur==o.subCur
                && subNext==o.subNext && subProc==o.subProc && hasCust==o.hasCust && hasPs4==o.hasPs4
                && playlist==o.playlist && survival==o.survival;
        }
    };
    static OuterKey last{};
    static int loggedCount=0;
    if(loggedCount>=120) return;
    OuterKey k;
    k.valid=true;
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kCurrent,k.mode);
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kProc,k.modeProc);
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kSubCurrent,k.subCur);
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kSubNext,k.subNext);
    ReadMemSafe(base+nl::rva::kModeInfo+nl::mode_info::kSubProc,k.subProc);
    uintptr_t custCtrl=0;
    k.hasCust=ReadMemSafe(base+nl::rva::kCustomizeTask+nl::customize_task::kController,custCtrl) && custCtrl!=0;
    const uint64_t tick=S().lastPvSelPs4Tick.load(std::memory_order_acquire);
    k.hasPs4=S().activePvSelPs4.load(std::memory_order_acquire)!=0 && tick!=0 && (GetTickCount64()-tick<=250);
    k.playlist=CallBoolSafe(S().ps4IsPlaylist);
    k.survival=CallBoolSafe(S().ps4IsSurvival);
    if(k==last) return;
    last=k;
    ++loggedCount;
    char buf[256]{};
    std::snprintf(buf,sizeof(buf),
        "[FT UI] 外层跳变 mode=%d(proc=%d) sub=%d/%d(proc=%d) cust=%d ps4Sel=%d playlist=%d survival=%d",
        k.mode,k.modeProc,k.subCur,k.subNext,k.subProc,k.hasCust?1:0,k.hasPs4?1:0,k.playlist?1:0,k.survival?1:0);
    Log(buf);
}

bool __fastcall HookPvSelPs4Ctrl(uintptr_t sel) {
    auto& st=S();
    const bool res=st.originalPvSelPs4Ctrl(sel);
    if(sel) {
        st.activePvSelPs4.store(sel,std::memory_order_release);
        st.lastPvSelPs4Tick.store(GetTickCount64(),std::memory_order_release);
        LogFtUiSelIfChanged(st.base,sel);
    }
    return res;
}

bool __fastcall HookPvSelPs4Dest(uintptr_t sel) {
    auto& st=S();
    uintptr_t expected=sel;
    if(st.activePvSelPs4.compare_exchange_strong(expected,0,std::memory_order_acq_rel)) {
        st.lastPvSelPs4Tick.store(0,std::memory_order_release);
    }
    return st.originalPvSelPs4Dest(sel);
}

// 在 SEH 保护下读取游戏内 MSVC SSO std::string（32 字节布局）。
bool ReadGameStringSafe(uintptr_t addr,char* outBuf,size_t outCap) {
    __try {
        if(!addr || !outBuf || outCap<2) return false;
        const size_t len=At<size_t>(addr+0x10);
        const size_t cap=At<size_t>(addr+0x18);
        if(len==0) { outBuf[0]='\0'; return true; }
        if(len>outCap-1 || cap<15 || cap>1048576 || len>cap) return false;
        const char* src=(cap>=16) ? At<const char*>(addr) : reinterpret_cast<const char*>(addr);
        if(!src) return false;
        std::memcpy(outBuf,src,len);
        outBuf[len]='\0';
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if(outBuf && outCap) outBuf[0]='\0';
        return false;
    }
}

std::string ReadGameString(uintptr_t addr) {
    char buf[256]{};
    return ReadGameStringSafe(addr,buf,sizeof(buf)) ? std::string(buf) : std::string();
}

int32_t ParseStageOwnerPv(std::string_view name) {
    size_t pos=std::string_view::npos;
    if(name.size()>=8 && name.substr(0,5)=="STGPV") pos=5;
    else if(name.size()>=10 && name.substr(0,7)=="STGD2PV") pos=7;
    else return -1;
    int32_t id=0;
    for(size_t i=0;i<3;++i) {
        const char c=name[pos+i];
        if(c<'0' || c>'9') return -1;
        id=id*10+(c-'0');
    }
    return id;
}

struct TargetAuthQuery {
    TargetStageAuthPlan plan;
    std::string mdataDir;
    int32_t sourcePvId=-1;
};

// 从已核查的 pv_db 内存只读提取目标舞台源曲的常驻场景/灯光 Auth3D。
bool CollectSongStageSamples(uintptr_t entry,int32_t targetStage,std::vector<StageFieldAuthSample>& samples) {
    samples.clear();
    for(int d=0;d<5;++d) {
        const uintptr_t vecAddr=entry+nl::pv_db::kEntryDifficulties+static_cast<uintptr_t>(d)*nl::pv_db::kDifficultyVectorStride;
        const uintptr_t diffBegin=At<uintptr_t>(vecAddr);
        const uintptr_t diffEnd=At<uintptr_t>(vecAddr+8);
        if(!diffBegin || diffEnd<=diffBegin || (diffEnd-diffBegin)%nl::pv_db::kDifficultySize!=0) continue;
        const size_t diffCount=(diffEnd-diffBegin)/nl::pv_db::kDifficultySize;
        if(diffCount>8) continue;
        for(size_t di=0;di<diffCount;++di) {
            const uintptr_t diff=diffBegin+di*nl::pv_db::kDifficultySize;
            const uintptr_t fBegin=At<uintptr_t>(diff+nl::pv_db::kDifficultyFieldsBegin);
            const uintptr_t fEnd=At<uintptr_t>(diff+nl::pv_db::kDifficultyFieldsEnd);
            if(!fBegin || fEnd<=fBegin || (fEnd-fBegin)%nl::pv_db::kFieldSize!=0) continue;
            const size_t fCount=(fEnd-fBegin)/nl::pv_db::kFieldSize;
            if(fCount>4096) continue;
            for(size_t fi=0;fi<fCount;++fi) {
                const uintptr_t f=fBegin+fi*nl::pv_db::kFieldSize;
                const int32_t st=At<int32_t>(f+nl::pv_db::kFieldStageIndex);
                if(st!=targetStage) continue;
                StageFieldAuthSample sample;
                const uintptr_t aBegin=At<uintptr_t>(f+nl::pv_db::kFieldAuth3dListBegin);
                const uintptr_t aEnd=At<uintptr_t>(f+nl::pv_db::kFieldAuth3dListEnd);
                if(aBegin && aEnd>aBegin && (aEnd-aBegin)%0x20==0 && (aEnd-aBegin)/0x20<=64) {
                    for(uintptr_t p=aBegin;p<aEnd;p+=0x20) {
                        auto n=ReadGameString(p);
                        if(!n.empty()) sample.auth3dNames.push_back(std::move(n));
                    }
                }
                sample.lightName=ReadGameString(f+nl::pv_db::kFieldLight);
                samples.push_back(std::move(sample));
            }
            if(!samples.empty()) return true;
        }
    }
    return false;
}

bool ReadPvDbBoundsSafe(uintptr_t base,uintptr_t& begin,uintptr_t& end) {
    __try {
        begin=At<uintptr_t>(base+nl::rva::kPvDb+nl::pv_db::kEntriesBegin);
        end=At<uintptr_t>(base+nl::rva::kPvDb+nl::pv_db::kEntriesEnd);
        return begin && end>begin && (end-begin)%sizeof(uintptr_t)==0 && (end-begin)/sizeof(uintptr_t)<=20000;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ReadEntryPtrSafe(uintptr_t slot,uintptr_t& entry,int32_t& pvId) {
    __try {
        entry=At<uintptr_t>(slot);
        if(!entry) return false;
        pvId=At<int32_t>(entry+nl::pv_db::kEntryId);
        return pvId>0 && pvId<1000000;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool CollectSongSamplesSafe(uintptr_t entry,int32_t targetStage,std::vector<StageFieldAuthSample>* out) {
    __try { return CollectSongStageSamples(entry,targetStage,*out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { out->clear(); return false; }
}

TargetAuthQuery QueryTargetStageAuth3d(int32_t targetStage,std::string_view targetStageName,bool includeLight) {
    TargetAuthQuery result;
    uintptr_t begin=0,end=0;
    if(!ReadPvDbBoundsSafe(S().base,begin,end)) return result;
    const int32_t ownerPv=ParseStageOwnerPv(targetStageName);
    uintptr_t bestEntry=0;
    int32_t bestPvId=-1;
    std::vector<StageFieldAuthSample> bestSamples;
    std::vector<StageFieldAuthSample> cur;

    for(uintptr_t slot=begin;slot<end;slot+=sizeof(uintptr_t)) {
        uintptr_t entry=0;
        int32_t pvId=-1;
        if(!ReadEntryPtrSafe(slot,entry,pvId)) continue;
        if(ownerPv>0 && pvId==ownerPv) {
            if(CollectSongSamplesSafe(entry,targetStage,&cur) && !cur.empty()) {
                bestEntry=entry;
                bestPvId=pvId;
                bestSamples=std::move(cur);
                break;
            }
        }
        if(CollectSongSamplesSafe(entry,targetStage,&cur) && cur.size()>bestSamples.size()) {
            bestEntry=entry;
            bestPvId=pvId;
            bestSamples=std::move(cur);
        }
    }
    if(!bestEntry || bestSamples.empty()) return result;
    result.sourcePvId=bestPvId;
    result.mdataDir=ReadGameString(bestEntry+nl::pv_db::kEntryMdataDir);
    result.plan=SelectTargetStageAuth3d(targetStageName,bestSamples,includeLight);
    return result;
}

void CleanupTargetAuth3d() {
    auto& st=S();
    auto& s=st.session;
    if(s.targetAuth.empty() && s.targetCategories.empty()) return;
    for(auto& t:s.targetAuth) {
        for(int32_t& h:t.handles) {
            if(st.handleIsValid && st.handleIsValid(&h)) {
                if(st.handleSetVisible) st.handleSetVisible(&h,false);
                if(st.handleSetEnabled) st.handleSetEnabled(&h,false);
                if(st.handleDestroy) st.handleDestroy(&h);
            }
        }
    }
    for(const auto& cat:s.targetCategories) {
        if(st.auth3dCatFree) st.auth3dCatFree(cat.c_str());
    }
    s.targetAuth.clear();
    s.targetCategories.clear();
    s.lastFieldKnown=false;
    s.lastFieldReplaced=false;
}

TargetAuth* FindTargetAuth(int32_t stage) {
    for(auto& t:S().session.targetAuth) if(t.stage==stage) return &t;
    return nullptr;
}

bool TargetAuthReady(int32_t stage) {
    const auto* t=FindTargetAuth(stage);
    return !t || t->created;
}

void SetTargetActive(TargetAuth& t,bool active) {
    auto& st=S();
    if(t.handles.empty() || t.active==active) { t.active=active; return; }
    t.active=active;
    for(int32_t& h:t.handles) {
        if(!st.handleIsValid || !st.handleIsValid(&h)) continue;
        if(active) {
            st.handleSetEnabled(&h,true);
            if(st.handleSetFrameReq) st.handleSetFrameReq(&h,0.0f);
            if(st.handleSetFrameMax) st.handleSetFrameMax(&h,-1.0f);
            st.handleSetPause(&h,false);
            st.handleSetVisible(&h,true);
        } else {
            st.handleSetVisible(&h,false);
            st.handleSetEnabled(&h,false);
        }
    }
}

// 只激活当前显示舞台携带的 Auth3D（stage<0 表示当前场未替换，全部隐藏）。
void ActivateTargetAuth(int32_t stage) {
    for(auto& t:S().session.targetAuth) SetTargetActive(t,t.created && t.stage==stage);
}

int32_t ActiveDisplayStage() {
    const auto& s=S().session;
    return s.lastFieldReplaced ? s.currentDisplayStage : -1;
}

void EnsureTargetAuth3dCreated() {
    auto& st=S();
    auto& s=st.session;
    // 必须等到首次 change_field（lastFieldKnown=true）才创建句柄：
    // 此时 state 7 已等待 TaskStage 加载完目标舞台对象集，Handle::create 才能正确绑定其中的 3D 对象。
    if(!s.active || !s.lastFieldKnown || s.targetAuth.empty()) return;
    bool pending=false;
    for(const auto& t:s.targetAuth) if(!t.created) pending=true;
    if(!pending) return;
    for(const auto& cat:s.targetCategories) {
        if(!st.auth3dCatDone || !st.auth3dCatDone(cat.c_str())) return;
    }
    for(auto& t:s.targetAuth) {
        if(t.created) continue;
        t.created=true;
        std::string handleList;
        for(const int32_t uid:t.uids) {
            int32_t h=-1;
            st.handleCreate(&h,uid);
            if(!st.handleIsValid(&h)) continue;
            if(st.handleLoadReq) st.handleLoadReq(&h);
            st.handleSetEnabled(&h,false);
            st.handleSetLooped(&h,true);
            st.handleSetPause(&h,false);
            st.handleSetVisible(&h,false);
            t.handles.push_back(h);
            t.patched.push_back(0);
            if(!handleList.empty()) handleList+=",";
            handleList+=std::to_string(uid)+"->"+std::to_string(h);
        }
        if(!t.uids.empty())
            Log("目标舞台 "+t.name+" 常驻 Auth3D 已就绪，已创建句柄="+std::to_string(t.handles.size())+"/"+std::to_string(t.uids.size())
                +" ("+handleList+")");
    }
    ActivateTargetAuth(ActiveDisplayStage());
}

void PatchLoadedTargetAuthVisibility() {
    auto& st=S();
    auto& s=st.session;
    if(!st.auth3dVisPatchSupported || !s.active || s.targetAuth.empty()) return;
    for(auto& t:s.targetAuth) {
        if(!t.created) continue;
        if(t.patched.size()!=t.handles.size()) t.patched.resize(t.handles.size(),0);
        for(size_t i=0;i<t.handles.size();++i) {
            if(t.patched[i]) continue;
            int32_t h=t.handles[i];
            if(!st.handleIsValid || !st.handleIsValid(&h)) { t.patched[i]=1; continue; }
            const int32_t uid=st.handleGetUid(&h);
            const char* a3dName=st.auth3dName?st.auth3dName(uid):nullptr;
            const std::string sceneName=a3dName?std::string(a3dName):std::to_string(uid);
            if(TryPatchLoadedAuth3dScene(st.base,h,t.name,sceneName,st.log)) t.patched[i]=1;
        }
    }
}

void RequestTargetStageAuth3d(int32_t targetStage,const std::string& targetName,bool includeLight) {
    auto& st=S();
    auto& s=st.session;
    if(FindTargetAuth(targetStage)) return;
    TargetAuth t;
    t.stage=targetStage;
    t.name=targetName;
    if(!st.auth3dGetUid || !st.auth3dCategory || !st.auth3dCatLoad || !st.auth3dCatDone || !st.handleCreate) {
        t.created=true;
        s.targetAuth.push_back(std::move(t));
        return;
    }
    const auto query=QueryTargetStageAuth3d(targetStage,targetName,includeLight);
    std::vector<std::string> names=query.plan.sceneNames;
    if(!query.plan.lightName.empty()) names.push_back(query.plan.lightName);

    std::string loadedSummary;
    for(const auto& name:names) {
        const int32_t uid=st.auth3dGetUid(name.c_str());
        if(uid<0) continue;
        const char* cat=st.auth3dCategory(uid);
        if(!cat || !cat[0]) continue;
        const std::string catStr(cat);
        if(std::find(s.targetCategories.begin(),s.targetCategories.end(),catStr)==s.targetCategories.end()) {
            st.auth3dCatLoad(catStr.c_str(),query.mdataDir.c_str());
            s.targetCategories.push_back(catStr);
        }
        if(std::find(t.uids.begin(),t.uids.end(),uid)==t.uids.end()) {
            t.uids.push_back(uid);
            if(!loadedSummary.empty()) loadedSummary+="、";
            loadedSummary+=name+"(uid="+std::to_string(uid)+",cat="+catStr+")";
        }
    }
    if(t.uids.empty()) t.created=true;
    else Log("已请求目标舞台 "+targetName+" 常驻 Auth3D（来源 PV"+std::to_string(query.sourcePvId)+" dir='"+query.mdataDir+"'）："+loadedSummary);
    s.targetAuth.push_back(std::move(t));
}

std::string StageName(int32_t index) {
    if(index<0 || !S().getStageName) return {};
    const char* name=S().getStageName(index);
    return name ? std::string(name) : std::string();
}

int32_t FindStageIndex(const std::string& name) {
    if(name.empty() || !S().getStageCount) return -1;
    const int32_t count=S().getStageCount();
    for(int32_t i=0;i<count && i<100000;++i) {
        const char* n=S().getStageName(i);
        if(n && _stricmp(n,name.c_str())==0) return i;
    }
    return -1;
}

uintptr_t CallGetSaveDataSafe(uintptr_t base) {
    using GetSaveDataFn=uintptr_t(__fastcall*)();
    __try {
        return reinterpret_cast<GetSaveDataFn>(base+nl::rva::kGetSaveData)();
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool ReadNativeScopeSafe(uintptr_t save,int32_t* outScope) {
    __try {
        if(!save || !outScope) return false;
        *outScope=At<int32_t>(save+nl::save_offsets::kScope);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string ReadGameSaveDirectory() {
    const auto base=S().base;
    if(!base || !S().status.buildSupported) return {};
    return ReadGameString(base+nl::rva::kSaveDirString);
}

fs::path ResolveCloudSavePathLocked() {
    auto& st=S();
    if(!st.cloudPath.empty()) return st.cloudPath;
    const std::string dir=ReadGameSaveDirectory();
    if(!dir.empty()) {
        st.cloudPath=fs::path(diva::Wide(dir))/kCloudFileName;
        return st.cloudPath;
    }
    // 备选回退：仅当 %APPDATA%\SEGA\Project DIVA MEGA39's\Steam 下存在唯一账户目录时使用。
    wchar_t* appdata=nullptr;
    size_t appdataLen=0;
    if(_wdupenv_s(&appdata,&appdataLen,L"APPDATA")==0 && appdata) {
        const fs::path steamRoot=fs::path(appdata)/L"SEGA"/L"Project DIVA MEGA39's"/L"Steam";
        free(appdata);
        std::error_code ec;
        if(fs::exists(steamRoot,ec)) {
            std::vector<fs::path> dirs;
            for(const auto& entry:fs::directory_iterator(steamRoot,ec)) {
                if(entry.is_directory(ec)) dirs.push_back(entry.path());
            }
            if(dirs.size()==1) {
                st.cloudPath=dirs.front()/kCloudFileName;
                return st.cloudPath;
            }
        }
    }
    return {};
}

void EnsureCloudMigratedLocked() {
    auto& st=S();
    if(st.cloudMigrated) return;
    const fs::path cloud=ResolveCloudSavePathLocked();
    if(cloud.empty()) return;
    st.cloudMigrated=true;
    std::error_code ec;
    // 旧版写的是 DivaStageSwap.ini，不在 Steam 云同步范围（只同步 *.dat）：迁移到 DivaStageSwap.dat。
    const fs::path legacy=cloud.parent_path()/kLegacyCloudFileName;
    switch(MigrateLegacyCloudFile(st.settingsPath,legacy,cloud)) {
    case LegacyCloudMigration::Migrated:
        Log("已把旧的 DivaStageSwap.ini 迁移为 DivaStageSwap.dat（游戏只云同步 .dat），旧文件改名为 DivaStageSwap.ini.migrated 保留。");
        break;
    case LegacyCloudMigration::Superseded:
        Log("存档目录已有 DivaStageSwap.dat（可能来自云端），以它为准；本机旧的 DivaStageSwap.ini 改名为 DivaStageSwap.ini.migrated 保留，未合并。");
        break;
    case LegacyCloudMigration::Failed:
        Log("警告：把旧的 DivaStageSwap.ini 迁移为 DivaStageSwap.dat 失败，本次继续使用本地设置："+diva::Utf8(cloud.wstring()));
        break;
    case LegacyCloudMigration::None:
        break;
    }
    if(fs::exists(cloud,ec)) {
        st.cloudTime=fs::last_write_time(cloud,ec);
        st.settings=LoadCombinedSettings(st.settingsPath,cloud);
        Log("已关联 Steam 云存档映射文件："+diva::Utf8(cloud.wstring())+"，"+FormatSettings(st.settings));
        // 旧版云存档没有收藏：把本地收藏补写进去（只补一次，之后以云存档为准）。
        std::string text;
        {
            std::ifstream in(cloud,std::ios::binary);
            if(in) { std::ostringstream buf; buf<<in.rdbuf(); text=buf.str(); }
        }
        if(!SettingsTextHasKey(text,"favorites") && !st.settings.favorites.empty()) {
            if(SaveCloudMappings(cloud,st.settings)) {
                st.cloudTime=fs::last_write_time(cloud,ec);
                Log("已把本地收藏（"+std::to_string(st.settings.favorites.size())+" 个）写入 Steam 云存档。");
            } else {
                Log("警告：把本地收藏写入云存档失败："+diva::Utf8(cloud.wstring()));
            }
        }
        return;
    }
    const SwapSettings local=LoadSettings(st.settingsPath);
    if(HasAnyMappings(local)) {
        if(SaveCloudMappings(cloud,local)) {
            st.cloudTime=fs::last_write_time(cloud,ec);
            Log("已自动将本地 settings.ini 舞台映射迁移至 Steam 云存档："+diva::Utf8(cloud.wstring()));
        } else {
            Log("警告：迁移舞台映射至云存档失败："+diva::Utf8(cloud.wstring()));
        }
    }
}

void ReloadSettingsIfChanged() {
    auto& st=S();
    std::lock_guard lock(st.settingsMutex);
    EnsureCloudMigratedLocked();
    std::error_code ecLocal,ecCloud;
    const auto localTime=fs::last_write_time(st.settingsPath,ecLocal);
    const bool localChanged=!ecLocal && localTime!=st.settingsTime;
    bool cloudChanged=false;
    fs::file_time_type cloudTime{};
    if(!st.cloudPath.empty()) {
        cloudTime=fs::last_write_time(st.cloudPath,ecCloud);
        cloudChanged=!ecCloud && cloudTime!=st.cloudTime;
    }
    if(!localChanged && !cloudChanged) return;
    if(localChanged) st.settingsTime=localTime;
    if(cloudChanged) st.cloudTime=cloudTime;
    st.settings=LoadCombinedSettings(st.settingsPath,st.cloudPath);
    Log("已重新读取设置："+FormatSettings(st.settings));
}

std::string JoinStages(const std::vector<int32_t>& v) {
    std::ostringstream out;
    for(size_t i=0;i<v.size();++i) {
        if(i) out<<",";
        out<<v[i]<<"("<<StageName(v[i])<<")";
    }
    return out.str();
}

// pv_game 加载 state 6：field_data 已构建完成、即将提交 TaskStage 预加载时改写舞台。
void RecordLast(int32_t pvId,const std::string& target,int replaced,int total,SwapScope scope,const std::string& note) {
    auto& st=S();
    std::lock_guard lock(st.lastMutex);
    st.last.valid=true;
    st.last.pvId=pvId;
    st.last.target=target;
    st.last.replacedFields=replaced;
    st.last.totalFields=total;
    st.last.scope=scope;
    st.last.note=note;
    ++st.last.sequence;
}

void PrepareSwapImpl(RawVecI32* indices);

void ResetSessionAfterFault() {
    CleanupTargetAuth3d();
    S().session=Session{};
    Log("舞台替换准备阶段发生访问异常，本次保持原舞台。");
}

void PrepareSwap(RawVecI32* indices) {
    __try { PrepareSwapImpl(indices); }
    __except(EXCEPTION_EXECUTE_HANDLER) { ResetSessionAfterFault(); }
}

bool Contains(const std::vector<int32_t>& v,int32_t x) { return std::find(v.begin(),v.end(),x)!=v.end(); }

void PrepareSwapImpl(RawVecI32* indices) {
    auto& st=S();
    CleanupTargetAuth3d();
    st.session=Session{};
    ReloadSettingsIfChanged();

    const uintptr_t pvGame=reinterpret_cast<uintptr_t>(indices)-nl::pv_game::kStageIndices;
    const uintptr_t pvEntry=At<uintptr_t>(pvGame+nl::pv_game::kPvEntry);
    const int32_t pvId=pvEntry ? At<int32_t>(pvEntry) : -1;
    st.pv=PvTracker{};
    st.pv.pvGame=pvGame;
    st.pv.pvId=pvId;
    st.pv.loaded=true;
    {
        std::lock_guard lock(st.hotMutex);
        st.hotRequest=-2;
    }
    const ResolvedTarget resolved=ResolveTarget(st.settings,pvId);
    const std::string& targetName=resolved.stage;
    int32_t target=-1;
    if(!targetName.empty()) {
        target=FindStageIndex(targetName);
        if(target<0) Log("PV"+std::to_string(pvId)+" 目标舞台 "+targetName+" 不在舞台数据库中，整首设置忽略。");
    }
    // 逐个映射（源舞台 → 目标舞台）。
    std::map<int32_t,int32_t> perSource;
    std::string perSourceLog;
    for(const auto& [src,dst]:SourceMappingsFor(st.settings,pvId)) {
        const int32_t si=FindStageIndex(src);
        if(si<0) { Log("PV"+std::to_string(pvId)+" 逐个映射的源舞台 "+src+" 不在舞台数据库中，忽略。"); continue; }
        int32_t di=-1;
        if(!IsKeepOriginal(dst)) {
            di=FindStageIndex(dst);
            if(di<0) { Log("PV"+std::to_string(pvId)+" 逐个映射的目标舞台 "+dst+" 不在舞台数据库中，忽略。"); continue; }
        }
        perSource[si]=di;
        if(!perSourceLog.empty()) perSourceLog+="，";
        perSourceLog+=src+"->"+(di<0?std::string("原样"):dst);
    }
    // 热切候选池：摄影棚批次优先，否则取收藏前 N 个。
    std::vector<int32_t> poolRequest;
    // 摄影棚模式会在播放中整批重载舞台，不再额外预加载热切候选。
    if(!st.settings.thumbnailStudio && st.settings.enabled && st.settings.hotSwitch && st.settings.hotSwitchPool>0 && st.hotSwitchSupported) {
        std::vector<int32_t> favorites;
        for(const auto& name:st.settings.favorites) {
            if(IsAet2dBackStage(name)) continue;
            const int32_t i=FindStageIndex(name);
            if(i>=0) favorites.push_back(i);
        }
        poolRequest=SelectHotPool(favorites,static_cast<size_t>(st.settings.hotSwitchPool));
    }
    if(target<0 && perSource.empty() && poolRequest.empty()) {
        RecordLast(pvId,targetName,0,0,resolved.scope,targetName.empty()?"未配置":"目标舞台不存在");
        if(st.settings.verboseLog) Log("PV"+std::to_string(pvId)+" 未配置目标舞台与热切候选，保持原样。");
        return;
    }

    const uintptr_t fieldBegin=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataBegin);
    const uintptr_t fieldEnd=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataEnd);
    if(!fieldBegin || fieldEnd<fieldBegin || (fieldEnd-fieldBegin)%nl::field::kSize!=0
       || (fieldEnd-fieldBegin)/nl::field::kSize>4096) {
        RecordLast(pvId,targetName,0,0,resolved.scope,"field_data 异常");
        Log("PV"+std::to_string(pvId)+" field_data 结构异常，放弃替换。");
        return;
    }
    const size_t fieldCount=(fieldEnd-fieldBegin)/nl::field::kSize;
    if(!indices->first || indices->last<indices->first || indices->end<indices->last
       || indices->last-indices->first>256) {
        RecordLast(pvId,targetName,0,static_cast<int>(fieldCount),resolved.scope,"stage_indices 异常");
        Log("PV"+std::to_string(pvId)+" stage_indices 结构异常，放弃替换。");
        return;
    }

    RemapRequest req;
    req.target=target;
    req.scope=resolved.scope;
    req.keepReplacedLoaded=!st.settings.hideSceneAuth3d;
    req.keepOriginalItems=st.settings.keepOriginalItems;
    req.perSource=perSource;
    req.extraPreload=poolRequest;
    for(size_t i=0;i<fieldCount;++i)
        req.fieldStages.push_back(At<int32_t>(fieldBegin+i*nl::field::kSize+nl::field::kStageIndex));
    req.loadIndices.assign(indices->first,indices->last);

    RemapPlan plan=PlanRemap(req,StageName);
    const auto replacedCount=std::count(plan.fieldReplaced.begin(),plan.fieldReplaced.end(),1);
    if(replacedCount==0 && plan.poolStages.empty()) {
        RecordLast(pvId,targetName,0,static_cast<int>(fieldCount),resolved.scope,"无可替换场");
        Log("PV"+std::to_string(pvId)+" 没有可替换的 3D 舞台场，保持原样。");
        return;
    }

    for(size_t i=0;i<fieldCount;++i) {
        const uintptr_t f=fieldBegin+i*nl::field::kSize;
        *reinterpret_cast<int32_t*>(f+nl::field::kStageIndex)=plan.fieldStages[i];
        if(st.settings.hideOriginalEffects && plan.fieldReplaced[i]) {
            // 仅将 vector.last 置为 vector.first（不释放/不重分配游戏堆内存），屏蔽原曲 2D AET 层与粒子。
            for(size_t j=0;j<4;++j) {
                const uintptr_t aetNameVec=f+nl::field::kAetNamesBegin+j*0x18;
                *reinterpret_cast<uintptr_t*>(aetNameVec+8)=At<uintptr_t>(aetNameVec);
                const uintptr_t aetIdVec=f+nl::field::kAetIdsBegin+j*0x18;
                *reinterpret_cast<uintptr_t*>(aetIdVec+8)=At<uintptr_t>(aetIdVec);
            }
            *reinterpret_cast<uintptr_t*>(f+nl::field::kPlayEffListBegin+8)=At<uintptr_t>(f+nl::field::kPlayEffListBegin);
            *reinterpret_cast<uintptr_t*>(f+nl::field::kStopEffListBegin+8)=At<uintptr_t>(f+nl::field::kStopEffListBegin);
        }
    }

    auto& s=st.session;
    s.active=true;
    s.pvGame=pvGame;
    s.pvId=pvId;
    s.target=target;
    s.targetName=target>=0?targetName:std::string();
    s.lighting=st.settings.lighting;
    s.hideScene=st.settings.hideSceneAuth3d;
    s.hideLight=st.settings.hideLightAuth3d;
    s.hideEffects=st.settings.hideOriginalEffects;
    s.keepItems=st.settings.keepOriginalItems;
    s.taskStageIndices=plan.loadIndices;
    for(const int32_t idx:plan.loadIndices) if(!Contains(plan.poolStages,idx)) s.hrcIndices.push_back(idx);
    s.fieldReplaced=plan.fieldReplaced;
    s.originalStages=req.fieldStages;
    s.plannedStages=plan.fieldStages;
    s.plannedReplaced=plan.fieldReplaced;
    s.originalLoad=req.loadIndices;
    s.loadedStages=plan.loadIndices;
    s.pool=plan.poolStages;
    if(s.hideEffects) s.hiddenEffects=static_cast<size_t>(replacedCount);

    RecordLast(pvId,s.targetName.empty()&&!perSource.empty()?std::string("逐个映射"):s.targetName,static_cast<int>(replacedCount),
               static_cast<int>(fieldCount),resolved.scope,replacedCount?std::string():std::string("仅预加载热切候选"));
    std::string extra;
    if(!plan.propObjsetStages.empty()) extra+=" 保留原舞台道具对象集="+JoinStages(plan.propObjsetStages);
    if(!perSourceLog.empty()) extra+=" 逐个映射="+perSourceLog;
    if(!plan.poolStages.empty()) extra+=" 热切候选="+JoinStages(plan.poolStages);
    if(plan.poolStages.size()<poolRequest.size()) extra+="（受 TaskStage 槽位上限，候选未全部加入）";
    std::string sourceTag=resolved.fromSong?"(单曲设置)":"(全局)";
    if(resolved.fromSlot && resolved.matchedSlot.IsValid()) {
        sourceTag=(resolved.fromSong?"(本曲槽位:":"(全局槽位:")+FormatStageSlotRef(resolved.matchedSlot)+")";
    }
    Log("PV"+std::to_string(pvId)+" 舞台替换：目标="+std::to_string(target)+"("+(target>=0?targetName:std::string("无整首目标"))+")"
        +" 替换field="+std::to_string(replacedCount)+"/"+std::to_string(fieldCount)
        +" 范围="+ScopeName(resolved.scope)+sourceTag
        +" 原舞台="+JoinStages(plan.replacedStages)
        +" 预加载 "+JoinStages(req.loadIndices)+" -> "+JoinStages(plan.loadIndices)
        +extra
        +" 光照="+LightingName(s.lighting)
        +" 屏蔽场景Auth3D="+(s.hideScene?"是":"否")
        +" 屏蔽灯光Auth3D="+(s.hideLight?"是":"否")
        +" 屏蔽2D光效与粒子="+(s.hideEffects?"是":"否")
        +" 保留原曲道具="+(s.keepItems?"是":"否"));

    // 原曲本来就预加载的舞台不需要携带 Auth3D（其场景 Auth3D 在原曲 field 中）；其余目标与热切候选都携带。
    std::vector<int32_t> carry=plan.targets;
    for(const int32_t p:plan.poolStages) if(!Contains(carry,p)) carry.push_back(p);
    for(const int32_t t:carry) {
        if(Contains(req.loadIndices,t)) continue;
        RequestTargetStageAuth3d(t,StageName(t),s.lighting==LightingMode::Target);
    }
}

bool IsSceneHandle(const int32_t* handle) {
    auto& s=S().session;
    if(!S().handleIsValid(handle)) return false;
    const int32_t uid=S().handleGetUid(handle);
    if(const auto it=s.sceneCache.find(uid);it!=s.sceneCache.end()) return it->second;
    const char* name=S().auth3dName(uid);
    const bool scene=name && IsSceneAuth3dName(name,s.keepItems);
    s.sceneCache[uid]=scene;
    if(S().settings.verboseLog) Log("Auth3D uid="+std::to_string(uid)+" "+(name?name:"(null)")+(scene?" -> 屏蔽":" -> 保留"));
    return scene;
}

void DisableHandle(int32_t* handle) {
    S().handleSetVisible(handle,false);
    S().handleSetEnabled(handle,false);
}

void ApplyFieldMasks(uintptr_t pvGame,size_t fieldIndex) {
    auto& s=S().session;
    if(fieldIndex>=s.fieldReplaced.size() || !s.fieldReplaced[fieldIndex]) return;
    const uintptr_t fieldBegin=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataBegin);
    const uintptr_t f=fieldBegin+fieldIndex*nl::field::kSize;
    if(s.hideScene) {
        auto* it=At<int32_t*>(f+nl::field::kAuth3dIdsBegin);
        auto* end=At<int32_t*>(f+nl::field::kAuth3dIdsEnd);
        for(;it && it<end;++it) {
            if(IsSceneHandle(it)) { DisableHandle(it); s.hiddenCurrent.push_back(it); ++s.hiddenScene; }
        }
    }
    if(s.hideLight) {
        auto* light=reinterpret_cast<int32_t*>(f+nl::field::kLightAuth3d);
        if(S().handleIsValid(light)) { DisableHandle(light); s.hiddenCurrent.push_back(light); ++s.hiddenLight; }
    }
}

// 原样写回 pv_game.stage_indices（只在原缓冲区内写，不在游戏堆上分配）。
bool WriteIndicesSafe(RawVecI32* indices,const int32_t* data,size_t count) {
    __try {
        if(static_cast<size_t>(indices->end-indices->first)<count) return false;
        for(size_t i=0;i<count;++i) indices->first[i]=data[i];
        indices->last=indices->first+count;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// 记录原曲 stage_indices 中的 STGPVnnnHRC 道具集，供诊断日志输出。
void LogHrcSets(const std::vector<int32_t>& original) {
    if(original.empty()) return;
    std::string hrc;
    for(const int32_t idx:original) {
        const auto name=StageName(idx);
        if(name.rfind("STGPV",0)==0 && name.size()>=8) {
            const auto set=name.substr(0,8)+"HRC";
            if(hrc.find(set)==std::string::npos) hrc+=(hrc.empty()?"":"、")+set;
        }
    }
    Log("保留原曲 stage_indices 供 HRC 道具对象集加载："+(hrc.empty()?std::string("（原曲无 STGPV 舞台，无 HRC 道具集）"):hrc));
}

void ResetStudio(const char* reason);
void TickStudio();
bool StudioBusy();

void __fastcall HookSetStageIndices(RawVecI32* indices) {
    const bool loader=_ReturnAddress()==reinterpret_cast<void*>(S().base+nl::rva::kTaskStageSetStageIndicesLoaderReturn);
    std::vector<int32_t> original;
    if(loader) {
        if(indices && indices->first && indices->last>=indices->first && indices->last-indices->first<=256)
            original.assign(indices->first,indices->last);
        PrepareSwap(indices);
    }
    if(loader && S().session.active && !S().session.taskStageIndices.empty()) {
        // TaskStage::set_stage_indices（0x5C0C90 -> 0x5C0180）只读复制向量内容到 TaskStage+0xF98。
        // 传入局部 RawVecI32 可不受原 stage_indices 容量限制，并天然保留原曲 stage_indices 给紧随其后的 HRC 循环。
        auto& load=S().session.taskStageIndices;
        RawVecI32 local{load.data(),load.data()+load.size(),load.data()+load.size()};
        if(!S().session.keepItems) {
            auto& hrc=S().session.hrcIndices;
            WriteIndicesSafe(indices,hrc.data(),hrc.size());
        }
        S().originalSetStageIndices(&local);
        if(S().session.keepItems) LogHrcSets(original);
        return;
    }
    S().originalSetStageIndices(indices);
}

void __fastcall HookTaskStageClose() {
    auto& s=S().session;
    if(s.active && (s.resetGlow || s.skippedDscBloom || s.skippedDscColorColle || s.skippedDscToneTrans || s.skippedDscLight)) {
        Log("PV"+std::to_string(s.pvId)+" 光照/泛光解耦统计：glow复位="+std::to_string(s.resetGlow)
            +" 跳过镜头光照="+std::to_string(s.skippedPvCut)
            +" 拦截DSC(BLOOM="+std::to_string(s.skippedDscBloom)
            +" CC="+std::to_string(s.skippedDscColorColle)
            +" TONE="+std::to_string(s.skippedDscToneTrans)
            +" LIGHT="+std::to_string(s.skippedDscLight)+")");
    }
    ResetStudio("退出 PV");
    CleanupTargetAuth3d();
    S().session.active=false;
    S().session.currentFieldReplaced=false;
    S().session.hiddenCurrent.clear();
    S().pv=PvTracker{};
    {
        std::lock_guard lock(S().hotMutex);
        S().hotRequest=-2;
    }
    S().originalTaskStageClose();
}

int32_t ReadFieldStageSafe(uintptr_t pvGame,size_t field) {
    __try {
        const uintptr_t begin=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataBegin);
        const uintptr_t end=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataEnd);
        if(!begin || end<=begin || field>=(end-begin)/nl::field::kSize) return -1;
        return At<int32_t>(begin+field*nl::field::kSize+nl::field::kStageIndex);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

void TrackDisplayedStage(int32_t stage) {
    auto& pv=S().pv;
    if(stage!=pv.displayedStage) {
        pv.displayedStage=stage;
        pv.shownTick=GetTickCount64();
    }
}

void __fastcall HookChangeField(uintptr_t pvGame,size_t field,int64_t dscTime,int64_t currTime) {
    auto& s=S().session;
    const bool track=(s.active && pvGame==s.pvGame);
    if(track) {
        s.currentFieldReplaced=(field<s.fieldReplaced.size() && s.fieldReplaced[field]!=0);
        s.hiddenCurrent.clear();
    }
    S().originalChangeField(pvGame,field,dscTime,currTime);
    if(S().pv.loaded && pvGame==S().pv.pvGame) {
        S().pv.started=true;
        TrackDisplayedStage(ReadFieldStageSafe(pvGame,field));
    }
    if(!track) return;
    ApplyFieldMasks(pvGame,field);
    s.lastFieldKnown=true;
    s.lastFieldReplaced=s.currentFieldReplaced;
    s.currentDisplayStage=field<s.fieldReplaced.size()?ReadFieldStageSafe(pvGame,field):-1;
    EnsureTargetAuth3dCreated();
    ActivateTargetAuth(ActiveDisplayStage());
    if(S().settings.verboseLog)
        Log("change_field "+std::to_string(field)+" 当前舞台计数：屏蔽场景="+std::to_string(s.hiddenScene)
            +" 屏蔽灯光="+std::to_string(s.hiddenLight)+" 跳过镜头光照="+std::to_string(s.skippedPvCut));
}

void __fastcall HookSetPvCut(int32_t cut) {
    auto& s=S().session;
    if(s.active && s.lighting==LightingMode::Target && cut>=0
       && static_cast<size_t>(cut)<s.fieldReplaced.size() && s.fieldReplaced[cut]) {
        ++s.skippedPvCut;
        return; // 保留 stage_set 已套用的目标舞台默认光照
    }
    S().originalSetPvCut(cut);
}

void __fastcall HookSetGlow(uintptr_t glow) {
    auto& st=S();
    auto& s=st.session;
    if(s.active && s.lighting==LightingMode::Target && s.currentFieldReplaced && st.getRender) {
        if(const uintptr_t rend=st.getRender()) {
            // 在套用目标舞台 glow 前复位未在 set_glow 内置默认值的字段，防止原曲高曝光/泛光残留。
            static constexpr float kOne3[3]={1.0f,1.0f,1.0f};
            static constexpr float kTwo3[3]={2.0f,2.0f,2.0f};
            if(st.renderSetExposure) st.renderSetExposure(rend,1.0f);
            if(st.renderSetGamma) st.renderSetGamma(rend,1.0f);
            if(st.renderSetSaturatePower) st.renderSetSaturatePower(rend,1);
            if(st.renderSetFlareCoef) st.renderSetFlareCoef(rend,kOne3);
            if(st.renderSetSigma) st.renderSetSigma(rend,kTwo3);
            if(st.renderSetIntensity) st.renderSetIntensity(rend,kOne3);
            ++s.resetGlow;
        }
    }
    st.originalSetGlow(glow);
}

bool __fastcall HookSetBloom(uintptr_t pvGame,bool set,int32_t id,float duration) {
    auto& s=S().session;
    if(s.active && pvGame==s.pvGame && s.lighting==LightingMode::Target && s.lastFieldReplaced) {
        ++s.skippedDscBloom;
        return true;
    }
    return S().originalSetBloom(pvGame,set,id,duration);
}

bool __fastcall HookSetColorCorrection(uintptr_t pvGame,bool set,int32_t id,float duration) {
    auto& s=S().session;
    if(s.active && pvGame==s.pvGame && s.lighting==LightingMode::Target && s.lastFieldReplaced) {
        ++s.skippedDscColorColle;
        return true;
    }
    return S().originalSetColorCorrection(pvGame,set,id,duration);
}

void __fastcall HookSetToneTrans(uintptr_t render,const float* start,const float* end,int32_t idx) {
    auto& st=S();
    auto& s=st.session;
    const uintptr_t ret=reinterpret_cast<uintptr_t>(_ReturnAddress());
    if(s.active && s.lighting==LightingMode::Target && s.lastFieldReplaced
       && ret==st.base+nl::rva::kRenderSetToneTransDscReturn) {
        ++s.skippedDscToneTrans;
        return;
    }
    st.originalSetToneTrans(render,start,end,idx);
}

uintptr_t __fastcall HookGetLightSetImpl(int32_t index,uintptr_t ret) {
    auto& st=S();
    auto& s=st.session;
    if(s.active && s.lighting==LightingMode::Target && s.lastFieldReplaced
       && (ret==st.base+nl::rva::kDscLightPosReturn
           || ret==st.base+nl::rva::kDscCharaLightReturn
           || ret==st.base+nl::rva::kDscStageLightReturn)) {
        // 吸收 DSC_FT_LIGHT_POS / CHARA_LIGHT / STAGE_LIGHT 写入，保护目标舞台主光集不被篡改。
        static alignas(16) uint8_t sDummyLightSet[0x600]{};
        ++s.skippedDscLight;
        return reinterpret_cast<uintptr_t>(sDummyLightSet);
    }
    return st.originalGetLightSet(index);
}

// 0x4326E0 (get_light_set) 是 LTCG 叶子函数，调用点（如 Auth3d::Light::ctrl 0x2D2B19）依赖其不破坏 %r9 等易失寄存器。
// 用 42 字节手写包装桩保存/恢复 rdx/r8/r9/r10/r11，并把真实返回地址作为第 2 参数传给 HookGetLightSetImpl。
void* BuildGetLightSetStub() {
    void* mem=VirtualAlloc(nullptr,64,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    if(!mem) return nullptr;
    uint8_t* p=static_cast<uint8_t*>(mem);
    const uint8_t prolog[]={
        0x52,                         // push rdx
        0x41,0x50,                    // push r8
        0x41,0x51,                    // push r9
        0x41,0x52,                    // push r10
        0x41,0x53,                    // push r11  (5 pushes = 0x28, rsp 16-byte aligned)
        0x48,0x8B,0x54,0x24,0x28,     // mov rdx, [rsp+0x28] (caller return address)
        0x48,0x83,0xEC,0x20,          // sub rsp, 0x20 (shadow space, stays 16-byte aligned)
        0x48,0xB8                     // mov rax, imm64
    };
    std::memcpy(p,prolog,sizeof(prolog)); p+=sizeof(prolog);
    const uintptr_t fn=reinterpret_cast<uintptr_t>(&HookGetLightSetImpl);
    std::memcpy(p,&fn,sizeof(fn)); p+=sizeof(fn);
    const uint8_t epilog[]={
        0xFF,0xD0,                    // call rax
        0x48,0x83,0xC4,0x20,          // add rsp, 0x20
        0x41,0x5B,                    // pop r11
        0x41,0x5A,                    // pop r10
        0x41,0x59,                    // pop r9
        0x41,0x58,                    // pop r8
        0x5A,                         // pop rdx
        0xC3                          // ret
    };
    std::memcpy(p,epilog,sizeof(epilog));
    FlushInstructionCache(GetCurrentProcess(),mem,64);
    return mem;
}

void* __fastcall HookInput(int32_t player) {
    // 面板打开时玩家 0 读到玩家 1 的（空）输入，游戏菜单不再响应；其他玩家原样返回。
    if(S().inputCapture.load(std::memory_order_relaxed) && player==0) return S().originalInput(1);
    return S().originalInput(player);
}

// 摄影棚固定正面舞台全景镜头：直接覆写全局 CameraData (0xCC2B590) 并重算矩阵，
// 保证视锥裁剪与渲染相机 (0x1575300) 两套数据完全一致。
void ApplyStudioCameraSafe() {
    __try {
        const uintptr_t cam=S().base+nl::rva::kCameraData;
        // 正面略高机位俯瞰舞台中心：+Z 朝向舞台正面，FOV 40° 兼顾主背景与左右两翼。
        auto* pos=reinterpret_cast<float*>(cam+nl::camera_data::kPos);
        auto* intr=reinterpret_cast<float*>(cam+nl::camera_data::kIntr);
        auto* up=reinterpret_cast<float*>(cam+nl::camera_data::kUp);
        pos[0]=0.0f;  pos[1]=2.3f; pos[2]=6.5f;
        intr[0]=0.0f; intr[1]=1.4f; intr[2]=0.0f;
        *reinterpret_cast<float*>(cam+nl::camera_data::kRotZ)=0.0f;
        *reinterpret_cast<float*>(cam+nl::camera_data::kPers)=40.0f;
        *reinterpret_cast<float*>(cam+nl::camera_data::kClipNear)=0.05f;
        *reinterpret_cast<uint8_t*>(cam+nl::camera_data::kUseUp)=1;
        up[0]=0.0f;   up[1]=1.0f;  up[2]=0.0f;
        *reinterpret_cast<uint8_t*>(cam+nl::camera_data::kDiscontinuity2)=1;
        if(S().calcCameraMatrix) S().calcCameraMatrix();
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
}

void __fastcall HookUpdateCamera(uintptr_t a1,float a2,float a3) {
    if(S().studioCameraOverride.load(std::memory_order_relaxed)) ApplyStudioCameraSafe();
    S().originalUpdateCamera(a1,a2,a3);
}

// 保护 Auth3d::Light::ctrl (0x2D2B10)：合法 light_set 仅有 8 盏灯（0..7），
// 过滤 id 越界（如 -1 或未初始化值），彻底杜绝 light_data::get_ambient (0x432AE0) 访问违例。
void __fastcall HookAuth3dLightCtrl(uintptr_t light) {
    if(!light) return;
    const int32_t id=At<int32_t>(light+0x08);
    if(id<0 || id>=8) return;
    S().originalAuth3dLightCtrl(light);
}

// GetInputState 第 25 字节起的特征（前 25 字节可能已被其他 Mod 的 Detours 改写）。
bool CheckInputSite(uintptr_t address) {
    static const uint8_t tail[]={0x49,0x8B,0x48,0x08,0x49,0x2B,0x08,0x48,0xF7,0xE9};
    const auto* p=reinterpret_cast<const uint8_t*>(address);
    if(std::memcmp(p+25,tail,sizeof(tail))!=0) {
        Log("GetInputState 特征不符，面板打开时无法屏蔽游戏输入。");
        return false;
    }
    return true;
}

bool VerifyBuild(uintptr_t base) {
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE) return false;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
    return nt->Signature==IMAGE_NT_SIGNATURE
        && nt->FileHeader.TimeDateStamp==nl::build::kTimestamp
        && nt->OptionalHeader.SizeOfImage==nl::build::kImageSize;
}

// 原版字节或已被其他 Mod 以 E9 跳转接管（Detours 会沿链挂接）均可接受。
bool CheckSite(const char* name,uintptr_t address,const std::vector<uint8_t>& expected) {
    const auto* p=reinterpret_cast<const uint8_t*>(address);
    if(std::memcmp(p,expected.data(),expected.size())==0) return true;
    if(p[0]==0xE9) { Log(std::string(name)+" 已被其他 Mod 接管（E9），沿用其跳板链挂接。"); return true; }
    std::ostringstream hex;
    for(size_t i=0;i<expected.size();++i) { char b[4]; std::snprintf(b,sizeof(b),"%02X ",p[i]); hex<<b; }
    Log(std::string(name)+" 字节不符，实际："+hex.str());
    return false;
}
}

void InitRuntime(const fs::path& modHome,LogFn log) {
    auto& st=S();
    std::lock_guard lock(st.settingsMutex);
    st.home=modHome;
    st.settingsPath=modHome/"settings.ini";
    st.log=std::move(log);
    std::error_code ec;
    st.settingsTime=fs::last_write_time(st.settingsPath,ec);
    st.settings=LoadSettings(st.settingsPath);
    EnsureCloudMigratedLocked();
    Log("DivaStageSwap 初始化，设置："+FormatSettings(st.settings));
}

void InstallHooks() {
    auto& st=S();
    st.base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(!VerifyBuild(st.base)) {
        st.status.diagnostic="游戏构建与已核查的 PC 1.03 不符，未安装任何原生 Hook。";
        Log(st.status.diagnostic);
        return;
    }
    st.status.buildSupported=true;
    st.status.base=st.base;
    const uintptr_t b=st.base;
    const bool sitesOk=
        CheckSite("change_field",b+nl::rva::kPvGameChangeField,{0x48,0x85,0xD2,0x0F,0x84})
        && CheckSite("task_stage_set_stage_indices",b+nl::rva::kTaskStageSetStageIndices,{0x40,0x53,0x48,0x83,0xEC,0x20})
        && CheckSite("task_stage_close",b+nl::rva::kTaskStageClose,{0x48,0x83,0xEC,0x28,0xE8})
        && CheckSite("set_pv_cut",b+nl::rva::kLightParamSetPvCut,{0x8B,0xD1,0xE9})
        && CheckSite("set_glow",b+nl::rva::kLightParamSetGlow,{0x48,0x83,0xEC,0x28,0x4C,0x8B,0xD1})
        && CheckSite("set_bloom",b+nl::rva::kPvGameSetBloom,{0x48,0x83,0xEC,0x28,0x41,0x8B,0xC8})
        && CheckSite("set_color_correction",b+nl::rva::kPvGameSetColorCorrection,{0x48,0x83,0xEC,0x28,0x41,0x8B,0xC8})
        && CheckSite("set_tone_trans",b+nl::rva::kRenderSetToneTrans,{0x40,0x53,0xF3,0x0F,0x10,0x15})
        && CheckSite("get_light_set",b+nl::rva::kGetLightSet,{0x48,0x63,0xC1,0x48,0x8D,0x0D})
        && CheckSite("加载调用点",b+nl::rva::kTaskStageSetStageIndicesLoaderReturn-5,{0xE8});
    if(!sitesOk) {
        st.status.diagnostic="Hook 点字节校验失败，未安装原生 Hook。";
        Log(st.status.diagnostic);
        return;
    }

    st.getStageName=reinterpret_cast<GetStageNameFn>(b+nl::rva::kStageDbGetName);
    st.getStageCount=reinterpret_cast<GetStageCountFn>(b+nl::rva::kStageDbGetCount);
    st.auth3dName=reinterpret_cast<Auth3dNameFn>(b+nl::rva::kAuth3dGetNameByUid);
    st.auth3dCategory=reinterpret_cast<Auth3dNameFn>(b+nl::rva::kAuth3dGetCategoryByUid);
    st.auth3dGetUid=reinterpret_cast<Auth3dGetUidFn>(b+nl::rva::kAuth3dGetUidByName);
    st.auth3dCatLoad=reinterpret_cast<Auth3dCatLoadFn>(b+nl::rva::kAuth3dCategoryLoadReq);
    st.auth3dCatDone=reinterpret_cast<Auth3dCatDoneFn>(b+nl::rva::kAuth3dCategoryLoadIsDone);
    st.auth3dCatFree=reinterpret_cast<Auth3dCatFreeFn>(b+nl::rva::kAuth3dCategoryFree);
    st.handleCreate=reinterpret_cast<HandleCreateFn>(b+nl::rva::kAuth3dHandleCreate);
    st.handleDestroy=reinterpret_cast<HandleDestroyFn>(b+nl::rva::kAuth3dHandleDestroy);
    st.handleLoadReq=reinterpret_cast<HandleDestroyFn>(b+nl::rva::kAuth3dHandleLoadReq);
    st.handleIsValid=reinterpret_cast<HandleBoolFn>(b+nl::rva::kAuth3dHandleIsValid);
    st.handleGetUid=reinterpret_cast<HandleUidFn>(b+nl::rva::kAuth3dHandleGetUid);
    st.handleSetFrameReq=reinterpret_cast<HandleSetFloatFn>(b+nl::rva::kAuth3dHandleSetFrameReq);
    st.handleSetFrameMax=reinterpret_cast<HandleSetFloatFn>(b+nl::rva::kAuth3dHandleSetFrameMax);
    st.handleSetPause=reinterpret_cast<HandleSetFn>(b+nl::rva::kAuth3dHandleSetPause);
    st.handleSetEnabled=reinterpret_cast<HandleSetFn>(b+nl::rva::kAuth3dHandleSetEnabled);
    st.handleSetLooped=reinterpret_cast<HandleSetFn>(b+nl::rva::kAuth3dHandleSetLooped);
    st.handleSetVisible=reinterpret_cast<HandleSetFn>(b+nl::rva::kAuth3dHandleSetVisible);
    st.originalChangeField=reinterpret_cast<ChangeFieldFn>(b+nl::rva::kPvGameChangeField);
    st.originalSetStageIndices=reinterpret_cast<SetStageIndicesFn>(b+nl::rva::kTaskStageSetStageIndices);
    st.originalTaskStageClose=reinterpret_cast<TaskStageCloseFn>(b+nl::rva::kTaskStageClose);
    st.originalSetPvCut=reinterpret_cast<SetPvCutFn>(b+nl::rva::kLightParamSetPvCut);
    st.originalSetGlow=reinterpret_cast<SetGlowFn>(b+nl::rva::kLightParamSetGlow);
    st.getRender=reinterpret_cast<GetRenderFn>(b+nl::rva::kGetRender);
    st.renderSetExposure=reinterpret_cast<RenderSetFloatFn>(b+nl::rva::kRenderSetExposure);
    st.renderSetGamma=reinterpret_cast<RenderSetFloatFn>(b+nl::rva::kRenderSetGamma);
    st.renderSetSaturatePower=reinterpret_cast<RenderSetIntFn>(b+nl::rva::kRenderSetSaturatePower);
    st.renderSetFlareCoef=reinterpret_cast<RenderSetVec3Fn>(b+nl::rva::kRenderSetFlareCoef);
    st.renderSetSigma=reinterpret_cast<RenderSetVec3Fn>(b+nl::rva::kRenderSetSigma);
    st.renderSetIntensity=reinterpret_cast<RenderSetVec3Fn>(b+nl::rva::kRenderSetIntensity);
    st.originalSetToneTrans=reinterpret_cast<RenderSetToneTransFn>(b+nl::rva::kRenderSetToneTrans);
    st.originalSetBloom=reinterpret_cast<PvPostProcessFn>(b+nl::rva::kPvGameSetBloom);
    st.originalSetColorCorrection=reinterpret_cast<PvPostProcessFn>(b+nl::rva::kPvGameSetColorCorrection);
    st.originalGetLightSet=reinterpret_cast<GetLightSetFn>(b+nl::rva::kGetLightSet);
    st.getStageInfo=reinterpret_cast<GetStageInfoFn>(b+nl::rva::kPvGameGetStageInfo);
    st.stageInfoSetStage=reinterpret_cast<StageInfoSetFn>(b+nl::rva::kTaskStageInfoSetStage);
    st.stageInfoCheck=reinterpret_cast<StageInfoCheckFn>(b+nl::rva::kTaskStageInfoCheck);
    st.stageInfoSetDisplay=reinterpret_cast<StageInfoDisplayFn>(b+nl::rva::kTaskStageInfoSetStageDisplay);
    st.currentSetStageDisplay=reinterpret_cast<CurrentStageDisplayFn>(b+nl::rva::kTaskStageCurrentSetStageDisplay);
    // 热切只调用（不挂钩）这些函数；字节不符时只关闭热切，不影响播前替换。
    st.hotSwitchSupported=
        CheckSite("get_stage_info 跳转桩",b+nl::rva::kPvGameGetStageInfo,{0xE9})
        && CheckSite("task_stage_info::set_stage",b+nl::rva::kTaskStageInfoSetStage,{0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0xD9,0xE8})
        && CheckSite("task_stage_info::check",b+nl::rva::kTaskStageInfoCheck,{0x48,0x83,0xEC,0x28,0x8B,0x09,0xE8})
        && CheckSite("task_stage_info::set_stage_display",b+nl::rva::kTaskStageInfoSetStageDisplay,{0x40,0x53,0x48,0x83,0xEC,0x20,0x8B,0x09,0x0F,0xB6,0xDA,0xE8})
        && CheckSite("task_stage_current_set_stage_display 跳转桩",b+nl::rva::kTaskStageCurrentSetStageDisplay,{0xE9});
    if(!st.hotSwitchSupported) Log("播中热切所需函数字节不符，已关闭热切（播前替换不受影响）。");
    st.taskStageGet=reinterpret_cast<TaskStageGetFn>(b+nl::rva::kTaskStageGet);
    st.soundGet=reinterpret_cast<SoundStreamGetFn>(b+nl::rva::kSoundStreamGet);
    st.soundIsPlaying=reinterpret_cast<SoundStreamIsPlayingFn>(b+nl::rva::kSoundStreamIsPlaying);
    st.soundSetPause=reinterpret_cast<SoundStreamSetPauseFn>(b+nl::rva::kSoundStreamSetPause);
    st.originalPvDataCtrl=reinterpret_cast<PvDataCtrlFn>(b+nl::rva::kPvDataCtrl);
    // 摄影棚批量渲染：定格 PV 的 pv_data::ctrl Hook 与 TaskStage / 音乐函数；不符时只关闭摄影棚。
    st.studioSupported=st.hotSwitchSupported
        && CheckSite("pv_data::ctrl",b+nl::rva::kPvDataCtrl,{0x40,0x53,0x55,0x41,0x54,0x41,0x57,0x48,0x81,0xEC,0x98,0x00,0x00,0x00})
        && CheckSite("pv_data::ctrl 暂停门",b+nl::rva::kPvDataPauseGateReturn,{0x48,0x8B,0x83,0x40,0xBF,0x02,0x00})
        && CheckSite("TaskStage 取实例",b+nl::rva::kTaskStageGet,{0x40,0x53,0x48,0x83,0xEC,0x20,0x65,0x48,0x8B,0x04,0x25,0x58,0x00,0x00,0x00})
        && CheckSite("TaskStage 加载完成判断",b+0x1A558760,{0x48,0x8B,0x81,0xA0,0x0F,0x00,0x00,0x48,0x39,0x81,0x98,0x0F,0x00,0x00})
        && CheckSite("task_stage_info 构造",b+0x5BFEF0,{0x48,0x83,0xEC,0x28,0x49,0x83,0xF8,0x25})
        && CheckSite("音乐流获取",b+nl::rva::kSoundStreamGet,{0x83,0xF9,0x01,0x77})
        && CheckSite("音乐流暂停",b+nl::rva::kSoundStreamSetPause,{0x88,0x91,0xD0,0x00,0x00,0x00,0xE9});
    if(!st.studioSupported) Log("摄影棚批量渲染所需函数字节不符，已关闭摄影棚模式。");
    // 不在 pv_data::ctrl 入口挂 Hook（XSongPack.dll 已挂，叠加会闪退）：只核对调用点，摄影棚运行时才临时改写。
    if(st.studioSupported) {
        for(const uintptr_t site:nl::rva::kPvDataCtrlCallSites)
            if(!CallTargets(b+site,b+nl::rva::kPvDataCtrl)) {
                st.studioSupported=false;
                Log("摄影棚：pv_data::ctrl 调用点 0x"+[&]{ char t[16]; std::snprintf(t,sizeof(t),"%llX",static_cast<unsigned long long>(site)); return std::string(t); }()+" 不符，已关闭摄影棚模式。");
            }
    }
    if(st.studioSupported) {
        st.freezeStub=BuildFreezeStub(&st.freezePvData,static_cast<int32_t>(nl::pv_data::kCurrTime),b+nl::rva::kPvDataCtrl);
        if(st.freezeStub) SetFreezeStubTarget(st.freezeStub,reinterpret_cast<void*>(b+nl::rva::kPvDataCtrl));
        else { st.studioSupported=false; Log("摄影棚：无法在游戏附近分配定格桩内存，已关闭摄影棚模式。"); }
    }
    st.studioCameraSupported=
        CheckSite("UpdateCamera",b+nl::rva::kUpdateCamera,{0x48,0x8B,0xC4,0x55,0x48,0x8D,0x68,0xE8,0x48,0x81,0xEC,0x10,0x01,0x00,0x00})
        && CheckSite("CalcCameraMatrix",b+nl::rva::kCalcCameraMatrix,{0x48,0x8B,0xC4,0x48,0x81,0xEC,0xE8,0x00,0x00,0x00,0x80,0x3D,0x27,0xF2,0x92,0x0C,0x00});
    if(st.studioCameraSupported) {
        st.originalUpdateCamera=reinterpret_cast<UpdateCameraFn>(b+nl::rva::kUpdateCamera);
        st.calcCameraMatrix=reinterpret_cast<CalcCameraMatrixFn>(b+nl::rva::kCalcCameraMatrix);
    }
    st.studioCharaHideSupported=
        CheckSite("rob_chara::set_disp_flag",b+nl::rva::kRobCharaSetDispFlag,{0x48,0x83,0xEC,0x28,0x80,0xA1,0x40,0x04,0x00,0x00,0xFE});
    if(st.studioCharaHideSupported)
        st.robCharaSetDisp=reinterpret_cast<RobCharaSetDispFn>(b+nl::rva::kRobCharaSetDispFlag);
    const bool lightCtrlOk=
        CheckSite("Auth3d::Light::ctrl",b+nl::rva::kAuth3dLightCtrl,{0x48,0x83,0xEC,0x38,0x4C,0x8B,0xC9,0x33,0xC9,0xE8,0xC2,0xFB,0x15,0x00});
    if(lightCtrlOk) st.originalAuth3dLightCtrl=reinterpret_cast<Auth3dLightCtrlFn>(b+nl::rva::kAuth3dLightCtrl);
    // 携带 Auth3D 显隐修补所需的结构体偏移校验（委托独立模块 auth3d_runtime_patch，不挂 Hook）。
    st.auth3dVisPatchSupported=VerifyAuth3dPatchSites(b,st.log);
    if(!st.auth3dVisPatchSupported) Log("携带 Auth3D 显隐修补特征字节不符，已停用（不影响舞台替换）。");
    const bool inputOk=CheckInputSite(b+nl::rva::kGetInputState);
    if(inputOk) st.originalInput=reinterpret_cast<InputFn>(b+nl::rva::kGetInputState);

    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalChangeField),reinterpret_cast<PVOID>(HookChangeField));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalSetStageIndices),reinterpret_cast<PVOID>(HookSetStageIndices));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalTaskStageClose),reinterpret_cast<PVOID>(HookTaskStageClose));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalSetPvCut),reinterpret_cast<PVOID>(HookSetPvCut));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalSetGlow),reinterpret_cast<PVOID>(HookSetGlow));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalSetBloom),reinterpret_cast<PVOID>(HookSetBloom));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalSetColorCorrection),reinterpret_cast<PVOID>(HookSetColorCorrection));
    void* lightSetStub=BuildGetLightSetStub();
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalSetToneTrans),reinterpret_cast<PVOID>(HookSetToneTrans));
    if(lightSetStub) DetourAttach(reinterpret_cast<PVOID*>(&st.originalGetLightSet),lightSetStub);
    if(st.studioCameraSupported) DetourAttach(reinterpret_cast<PVOID*>(&st.originalUpdateCamera),reinterpret_cast<PVOID>(HookUpdateCamera));
    if(lightCtrlOk) DetourAttach(reinterpret_cast<PVOID*>(&st.originalAuth3dLightCtrl),reinterpret_cast<PVOID>(HookAuth3dLightCtrl));
    if(inputOk) DetourAttach(reinterpret_cast<PVOID*>(&st.originalInput),reinterpret_cast<PVOID>(HookInput));
    const LONG commit=DetourTransactionCommit();
    if(commit!=NO_ERROR) {
        st.status.diagnostic="Detours 事务提交失败，错误码="+std::to_string(commit);
        Log(st.status.diagnostic);
        return;
    }
    st.status.hooksInstalled=true;
    st.status.inputHookInstalled=inputOk;
    st.status.diagnostic="原生 Hook 已安装。";

    // 可选挂接 PS4 Future Tone UI（PVselPS4）选曲控制/销毁帧，独立事务不影响主舞台替换 Hook。
    st.ps4IsPlaylist=reinterpret_cast<BoolNoArgFn>(b+nl::rva::kPvSelPs4IsPlaylist);
    st.ps4IsSurvival=reinterpret_cast<BoolNoArgFn>(b+nl::rva::kPvSelPs4IsSurvival);
    const bool ps4SitesOk=
        CheckSite("PVselPS4Ctrl",b+nl::rva::kPvSelPs4Ctrl,{0x48,0x8B,0xC4,0x48,0x89,0x58,0x10,0x48,0x89,0x70,0x18})
        && CheckSite("PVselPS4Dest",b+nl::rva::kPvSelPs4Dest,{0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57});
    if(ps4SitesOk) {
        st.originalPvSelPs4Ctrl=reinterpret_cast<PvSelPs4BoolFn>(b+nl::rva::kPvSelPs4Ctrl);
        st.originalPvSelPs4Dest=reinterpret_cast<PvSelPs4BoolFn>(b+nl::rva::kPvSelPs4Dest);
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        LONG r=DetourAttach(reinterpret_cast<PVOID*>(&st.originalPvSelPs4Ctrl),reinterpret_cast<PVOID>(HookPvSelPs4Ctrl));
        if(r==NO_ERROR) r=DetourAttach(reinterpret_cast<PVOID*>(&st.originalPvSelPs4Dest),reinterpret_cast<PVOID>(HookPvSelPs4Dest));
        if(r==NO_ERROR && DetourTransactionCommit()==NO_ERROR) {
            st.pvSelPs4Hooked=true;
        } else {
            if(r!=NO_ERROR) DetourTransactionAbort();
            st.originalPvSelPs4Ctrl=nullptr;
            st.originalPvSelPs4Dest=nullptr;
            Log("PVselPS4Ctrl/Dest Hook 挂接失败，FT UI 选曲跟随不可用（不影响 NSW 原版 UI）。");
        }
    }
    const bool ftActive=IsFutureToneModeImpl(b);
    Log(std::string("构建校验通过，已安装 change_field / task_stage_set_stage_indices / task_stage_close / set_pv_cut / set_glow / DSC后处理与灯光")
        +(inputOk?" / GetInputState":"")+(st.pvSelPs4Hooked?" / PVselPS4Ctrl+Dest":"")+" Hook。"
        +(ftActive?"当前已检测到 PS4 FT UI 模式。":"")
        +(st.hotSwitchSupported?"播中热切可用。":"")+(st.studioSupported?"摄影棚批量渲染可用。":""));
}

namespace {
// 在游戏线程执行一次热切（stage<0 恢复播前计划）。调用序列与 change_field 0x247DEB..0x247E28 一致。
void ExecuteHotSwitchImpl(int32_t stage) {
    auto& st=S();
    auto& s=st.session;
    if(stage>=0 && !Contains(s.loadedStages,stage)) {
        Log("热切请求的舞台 "+std::to_string(stage)+"("+StageName(stage)+") 未在本次 PV 预加载，忽略。");
        return;
    }
    if(stage==s.hotStage) return;
    const uintptr_t pvGame=s.pvGame;
    const uintptr_t fieldBegin=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataBegin);
    const uintptr_t fieldEnd=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataEnd);
    if(!fieldBegin || fieldEnd<=fieldBegin || (fieldEnd-fieldBegin)/nl::field::kSize!=s.originalStages.size()) {
        Log("热切：field_data 与加载期记录不一致，放弃。");
        return;
    }
    const HotSwitchFields hs=PlanHotSwitch(s.originalStages,s.plannedStages,s.plannedReplaced,stage,StageName);
    for(size_t i=0;i<hs.fieldStages.size();++i)
        *reinterpret_cast<int32_t*>(fieldBegin+i*nl::field::kSize+nl::field::kStageIndex)=hs.fieldStages[i];
    s.fieldReplaced=hs.fieldReplaced;

    const size_t cur=At<size_t>(pvGame+nl::pv_game::kCurrentField);
    const bool wasReplaced=s.currentFieldReplaced;
    const bool nowReplaced=cur<hs.fieldReplaced.size() && hs.fieldReplaced[cur]!=0;
    const int32_t show=cur<hs.fieldStages.size()?hs.fieldStages[cur]:-1;
    if(show>=0) {
        const uintptr_t f=fieldBegin+cur*nl::field::kSize;
        uint32_t info=0;
        st.getStageInfo(pvGame,&info,show);
        st.stageInfoSetStage(&info);
        if(st.stageInfoCheck(&info)) st.stageInfoSetDisplay(&info,At<uint8_t>(f+nl::field::kStageFlag)!=0);
        else st.currentSetStageDisplay(false);
    }
    // 光照：替换场保留 set_stage 套用的目标舞台默认光照；回到原舞台（或沿用原曲光照）时重新套用原曲按镜头光照。
    if(!nowReplaced || s.lighting==LightingMode::Original) st.originalSetPvCut(static_cast<int32_t>(cur));
    if(nowReplaced && !wasReplaced) {
        ApplyFieldMasks(pvGame,cur);
    } else if(!nowReplaced && wasReplaced) {
        for(int32_t* h:s.hiddenCurrent) {
            if(!st.handleIsValid(h)) continue;
            st.handleSetEnabled(h,true);
            st.handleSetVisible(h,true);
        }
        s.hiddenCurrent.clear();
    }
    s.currentFieldReplaced=nowReplaced;
    s.lastFieldReplaced=nowReplaced;
    s.currentDisplayStage=show;
    s.hotStage=stage;
    ActivateTargetAuth(ActiveDisplayStage());
    TrackDisplayedStage(show);
    Log("PV"+std::to_string(s.pvId)+" 播中热切："+(stage<0?std::string("恢复播前计划"):std::to_string(stage)+"("+StageName(stage)+")")
        +" 当前场="+std::to_string(cur)+" 显示="+std::to_string(show)+"("+StageName(show)+")"
        +" 替换场="+std::to_string(std::count(hs.fieldReplaced.begin(),hs.fieldReplaced.end(),1))+"/"+std::to_string(hs.fieldReplaced.size())
        +" 携带Auth3D就绪="+(TargetAuthReady(show)?"是":"否"));
}

void LogHotSwitchFault() { Log("播中热切发生访问异常，已放弃本次请求。"); }

void ExecuteHotSwitch(int32_t stage) {
    __try { ExecuteHotSwitchImpl(stage); }
    __except(EXCEPTION_EXECUTE_HANDLER) { LogHotSwitchFault(); }
}

void ProcessHotSwitch() {
    auto& st=S();
    int32_t request=-2;
    {
        std::lock_guard lock(st.hotMutex);
        if(st.hotRequest==-2) return;
        if(!st.session.active || !st.hotSwitchSupported) { st.hotRequest=-2; return; }
        // 首个场景前（加载 / 标题阶段）先保留请求，等进入首场后执行。
        if(!st.pv.started || !st.session.lastFieldKnown) return;
        request=st.hotRequest;
        st.hotRequest=-2;
    }
    ExecuteHotSwitch(request);
}
}

void TickRuntime() {
    auto& st=S();
    if(st.base) LogFtUiOuterIfChanged(st.base);
    auto& s=st.session;
    if(s.active && !s.targetAuth.empty()) {
        EnsureTargetAuth3dCreated();
        PatchLoadedTargetAuthVisibility();
    }
    TickStudio();
    if(!StudioBusy()) ProcessHotSwitch();
}

bool IsFutureToneMode() {
    return IsFutureToneModeImpl(S().base);
}

uintptr_t ActivePvSelPs4() {
    const auto& st=S();
    const uintptr_t sel=st.activePvSelPs4.load(std::memory_order_acquire);
    const uint64_t tick=st.lastPvSelPs4Tick.load(std::memory_order_acquire);
    if(!sel || !tick || GetTickCount64()-tick>250) return 0;
    return sel;
}

bool IsPs4PlaylistMode() {
    return CallBoolSafe(S().ps4IsPlaylist);
}

bool IsPs4SurvivalMode() {
    return CallBoolSafe(S().ps4IsSurvival);
}

HotSwitchState GetHotSwitchState() {
    auto& st=S();
    HotSwitchState out;
    out.inPv=st.pv.loaded;
    out.started=st.pv.started;
    out.pvId=st.pv.pvId;
    out.displayedStage=st.pv.displayedStage;
    {
        std::lock_guard lock(st.hotMutex);
        out.pending=st.hotRequest!=-2;
    }
    const auto& s=st.session;
    if(!out.inPv || !s.active || s.pvGame!=st.pv.pvGame || !st.hotSwitchSupported || StudioBusy()) return out;
    out.hotStage=s.hotStage;
    for(const int32_t idx:s.loadedStages) {
        if(IsAet2dBackStage(StageName(idx))) continue;
        HotSwitchStage e;
        e.stage=idx;
        e.ready=TargetAuthReady(idx);
        e.original=Contains(s.originalStages,idx);
        e.planned=Contains(s.plannedStages,idx);
        e.pool=Contains(s.pool,idx);
        out.stages.push_back(e);
    }
    out.available=out.stages.size()>=2;
    return out;
}

bool RequestHotSwitch(int32_t stage) {
    auto& st=S();
    if(!st.hotSwitchSupported || !st.session.active || !st.pv.loaded || StudioBusy()) return false;
    if(stage>=0 && !Contains(st.session.loadedStages,stage)) return false;
    std::lock_guard lock(st.hotMutex);
    st.hotRequest=stage<0?-1:stage;
    return true;
}

namespace {
bool ReadPvFrameSafe(uintptr_t base,uintptr_t pvGame,int32_t& gameType,bool& paused,int32_t& titleState) {
    __try {
        gameType=At<int32_t>(base+nl::rva::kGameType);
        paused=At<uint8_t>(pvGame+nl::pv_game::kPaused)!=0;
        titleState=At<int32_t>(pvGame+nl::pv_game::kTitleImageState);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}

PvFrameInfo GetPvFrameInfo() {
    auto& st=S();
    PvFrameInfo out;
    out.inPv=st.pv.loaded;
    out.started=st.pv.started;
    out.pvId=st.pv.pvId;
    out.displayedStage=st.pv.displayedStage;
    out.shownTick=st.pv.shownTick;
    if(!out.inPv || !st.base) return out;
    const auto& s=st.session;
    if(s.active && s.pvGame==st.pv.pvGame) {
        out.stageReady=TargetAuthReady(out.displayedStage);
    }
    out.displayedName=StageName(out.displayedStage);
    if(!ReadPvFrameSafe(st.base,st.pv.pvGame,out.gameType,out.paused,out.titleState)) out.inPv=false;
    return out;
}

void SetStudioCallbacks(std::function<std::vector<std::string>()> provider,std::function<StudioCapture(const std::string&)> status) {
    S().studioProvider=std::move(provider);
    S().studioStatus=std::move(status);
}

// ======== 摄影棚批量渲染（二期 M4）========
// 全部在游戏主线程（OnFrame / pv_data::ctrl）执行，不加锁。
namespace {
enum class StudioPhase { Idle, Loading, Settle, Capture, Finished };

struct StudioRun {
    StudioPhase phase=StudioPhase::Idle;
    uintptr_t pvGame=0;
    bool frozen=false;
    bool attempted=false;
    uint64_t armTick=0;
    uint64_t startTick=0;
    uint64_t tick=0;
    uint64_t loadedTick=0;
    std::vector<int32_t> queue;
    size_t next=0;
    std::vector<int32_t> batch;
    size_t batchPos=0;
    size_t batchIndex=0,batchCount=0,batchSize=8;
    size_t total=0,done=0,failed=0;
    int32_t current=-1;
    std::string currentName;
};

StudioRun& Studio() {
    static StudioRun run;
    return run;
}

constexpr uint64_t kStudioArmMs=3000;      // 首场开始后等待多久再定格
constexpr uint64_t kStudioSettleMs=1500;   // 切到舞台后稳定多久再截图
constexpr uint64_t kStudioAuthWaitMs=6000; // 常驻 Auth3D 未就绪时最多再等
constexpr uint64_t kStudioCaptureMs=10000; // 单张截图超时
constexpr uint64_t kStudioLoadMs=120000;   // 单批加载超时

bool ReadTaskStageSafe(uintptr_t ts,int32_t& state,bool& loadEmpty) {
    __try {
        state=At<int32_t>(ts+nl::task_stage::kState);
        loadEmpty=At<uintptr_t>(ts+nl::task_stage::kLoadBegin)==At<uintptr_t>(ts+nl::task_stage::kLoadEnd);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// 在 TaskStage 的 37 个槽中找到 stage，构造 task_stage_info（int16 load_index | uint16 load_counter << 16，同 0x5BFEF0）。
bool FindLoadedInfoSafe(uintptr_t ts,int32_t stage,uint32_t& info) {
    __try {
        for(size_t i=0;i<nl::task_stage::kStageCount;++i) {
            const uintptr_t e=ts+nl::task_stage::kStages+i*nl::task_stage::kStageStride;
            if(At<int32_t>(e+nl::task_stage::kStageIndex)!=stage) continue;
            info=static_cast<uint32_t>(i)|(static_cast<uint32_t>(At<uint16_t>(e+nl::task_stage::kStageCounter))<<16);
            return true;
        }
        return false;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool SubmitStagesSafe(const int32_t* data,size_t count) {
    __try {
        RawVecI32 local{const_cast<int32_t*>(data),const_cast<int32_t*>(data)+count,const_cast<int32_t*>(data)+count};
        S().originalSetStageIndices(&local); // 跳板直达原函数：只把列表追加进 TaskStage+0xF98
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ShowStageSafe(const uint32_t* info) {
    __try {
        auto& st=S();
        if(!st.stageInfoCheck(info)) return false;
        st.stageInfoSetStage(info);
        st.stageInfoSetDisplay(info,true);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int PauseMusicSafe() {
    __try {
        auto& st=S();
        int paused=0;
        for(int32_t i=0;i<2;++i) {
            const uintptr_t stream=st.soundGet(i);
            if(stream && st.soundIsPlaying(stream)) { st.soundSetPause(stream,true); ++paused; }
        }
        return paused;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// 按 DSC MIKU_DISP 的做法隐藏/恢复全部角色（playdata[0..5].disp + rob_chara::set_disp_flag）。
int SetStudioCharasVisibleSafe(uintptr_t pvGame,bool visible) {
    __try {
        auto& st=S();
        if(!pvGame || !st.studioCharaHideSupported || !st.robCharaSetDisp) return -1;
        const uintptr_t base=pvGame+nl::pv_game::kPvData+nl::pv_data::kPlayData;
        int count=0;
        for(size_t i=0;i<nl::pv_data::kPlayDataCount;++i) {
            const uintptr_t entry=base+i*nl::pv_data::kPlayDataStride;
            *reinterpret_cast<uint8_t*>(entry+nl::pv_data::kPlayDataDisp)=visible?1:0;
            const uintptr_t rob=At<uintptr_t>(entry+nl::pv_data::kPlayDataRobChara);
            if(rob) { st.robCharaSetDisp(rob,visible?1:0); ++count; }
        }
        return count;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

bool ApplyStudioMasksSafe(uintptr_t pvGame) {
    __try {
        const size_t cur=At<size_t>(pvGame+nl::pv_game::kCurrentField);
        ApplyFieldMasks(pvGame,cur);
        // 摄影棚截纯空舞台：把当前 field 中所有原曲 Auth3D（含 ITMPV 道具与 EFFCHRPV 角色特效）一并隐藏。
        const uintptr_t fieldBegin=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataBegin);
        const uintptr_t fieldEnd=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataEnd);
        if(fieldBegin && fieldEnd>fieldBegin && cur<(fieldEnd-fieldBegin)/nl::field::kSize) {
            const uintptr_t f=fieldBegin+cur*nl::field::kSize;
            auto* it=At<int32_t*>(f+nl::field::kAuth3dIdsBegin);
            auto* end=At<int32_t*>(f+nl::field::kAuth3dIdsEnd);
            for(;it && it<end;++it)
                if(S().handleIsValid(it)) DisableHandle(it);
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::string Elapsed(uint64_t ms) {
    const uint64_t sec=ms/1000;
    return std::to_string(sec/60)+" 分 "+std::to_string(sec%60)+" 秒";
}

void FinishStudio(const std::string& why) {
    auto& r=Studio();
    r.phase=StudioPhase::Finished;
    r.current=-1;
    r.currentName.clear();
    Log("摄影棚批量渲染"+why+"：成功 "+std::to_string(r.done)+" 张、失败 "+std::to_string(r.failed)+" 张、共 "+std::to_string(r.total)
        +" 个舞台，用时 "+Elapsed(GetTickCount64()-r.startTick)+"。PV 保持定格，请从暂停菜单退出。");
}

void HideCurrentStageSafe() {
    __try {
        if(S().currentSetStageDisplay) S().currentSetStageDisplay(false);
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
}

void SubmitNextBatch() {
    auto& st=S();
    auto& r=Studio();
    auto& s=st.session;
    if(r.next>=r.queue.size()) { FinishStudio("完成"); return; }
    r.batch.assign(r.queue.begin()+static_cast<std::ptrdiff_t>(r.next),
                   r.queue.begin()+static_cast<std::ptrdiff_t>(std::min(r.queue.size(),r.next+r.batchSize)));
    r.next+=r.batch.size();
    ++r.batchIndex;
    r.batchPos=0;
    // 先关掉当前舞台显示并销毁上一批携带的 Auth3D 句柄，再让 TaskStage 卸载旧舞台对象集。
    HideCurrentStageSafe();
    CleanupTargetAuth3d();
    std::vector<int32_t> sorted=r.batch;
    std::sort(sorted.begin(),sorted.end());
    Log("摄影棚：第 "+std::to_string(r.batchIndex)+"/"+std::to_string(r.batchCount)+" 批准备提交："+JoinStages(r.batch));
    if(!SubmitStagesSafe(sorted.data(),sorted.size())) {
        Log("摄影棚：提交第 "+std::to_string(r.batchIndex)+" 批舞台时发生访问异常，停止批量渲染。");
        r.failed+=r.batch.size();
        FinishStudio("中止");
        return;
    }
    // 摄影棚只携带目标舞台常驻场景 Auth3D（地板/天空/建筑），不加载歌曲动态灯光 Auth3D（_EFF_LT_）：
    // 舞台默认光照已由 TaskStage stage_set 原生套用，且可彻底避免 Light::ctrl 在未就绪/越界 light_id 上
    // 调用 light_data::get_ambient (0x432AE0) 触发 0xC0000005。
    for(const int32_t idx:r.batch) RequestTargetStageAuth3d(idx,StageName(idx),false);
    // 句柄要等 TaskStage 加载完本批对象集后再创建（见 EnsureTargetAuth3dCreated）。
    s.lastFieldKnown=false;
    r.phase=StudioPhase::Loading;
    r.tick=GetTickCount64();
    r.loadedTick=0;
}

void ShowNextInBatch() {
    auto& st=S();
    auto& r=Studio();
    auto& s=st.session;
    const uintptr_t ts=st.taskStageGet?st.taskStageGet():0;
    while(r.batchPos<r.batch.size()) {
        const int32_t stage=r.batch[r.batchPos];
        uint32_t info=0;
        Log("摄影棚：准备显示舞台 "+std::to_string(stage)+"("+StageName(stage)+")");
        if(ts && FindLoadedInfoSafe(ts,stage,info) && ShowStageSafe(&info)) {
            r.current=stage;
            r.currentName=StageName(stage);
            s.currentDisplayStage=stage;
            s.lastFieldReplaced=true;
            SetStudioCharasVisibleSafe(r.pvGame,false);
            ActivateTargetAuth(stage);
            TrackDisplayedStage(stage);
            r.phase=StudioPhase::Settle;
            r.tick=GetTickCount64();
            return;
        }
        Log("摄影棚：舞台 "+std::to_string(stage)+"("+StageName(stage)+") 未能加载或显示，跳过。");
        ++r.failed;
        ++r.batchPos;
    }
    SubmitNextBatch();
}

// 摄影棚运行期间把 pv_game::ctrl 的 call 0x24EB50 改指定格桩；返回主调用点是否都已改写。
bool SetFreezeCalls(bool on) {
    auto& st=S();
    if(!st.freezeStub || !st.base) return !on;
    const uintptr_t b=st.base;
    const uintptr_t fn=b+nl::rva::kPvDataCtrl;
    const uintptr_t stub=reinterpret_cast<uintptr_t>(st.freezeStub);
    size_t patched=0;
    for(size_t i=0;i<std::size(nl::rva::kPvDataCtrlCallSites);++i) {
        const uintptr_t site=b+nl::rva::kPvDataCtrlCallSites[i];
        if(on && !st.freezeSitePatched[i] && CallTargets(site,fn) && PatchCallTarget(site,stub)) st.freezeSitePatched[i]=true;
        if(!on && st.freezeSitePatched[i] && CallTargets(site,stub) && PatchCallTarget(site,fn)) st.freezeSitePatched[i]=false;
        if(st.freezeSitePatched[i]) ++patched;
    }
    return on?(st.freezeSitePatched[0] && st.freezeSitePatched[1]):patched==0;
}

void StartStudio(uintptr_t pvGame) {
    auto& st=S();
    auto& r=Studio();
    auto& s=st.session;
    r.attempted=true;
    r.pvGame=pvGame;
    r.startTick=GetTickCount64();
    r.batchSize=static_cast<size_t>(std::clamp(st.settings.thumbnailStudioBatch,1,16));
    std::vector<std::string> names=st.studioProvider?st.studioProvider():std::vector<std::string>{};
    for(const auto& n:names) {
        if(IsAet2dBackStage(n)) continue;
        const int32_t i=FindStageIndex(n);
        if(i>=0 && !Contains(r.queue,i)) r.queue.push_back(i);
    }
    r.total=r.queue.size();
    r.batchCount=(r.total+r.batchSize-1)/r.batchSize;
    if(r.queue.empty()) {
        r.phase=StudioPhase::Finished;
        Log("摄影棚：没有缺少缩略图的舞台（或舞台目录尚未就绪），本次不定格。");
        return;
    }
    st.freezePvData=pvGame+nl::pv_game::kPvData;
    if(!SetFreezeCalls(true)) {
        st.freezePvData=0;
        SetFreezeCalls(false);
        r.phase=StudioPhase::Finished;
        r.total=0;
        Log("摄影棚：无法改写 pv_data::ctrl 调用点，本次不定格、不批量渲染。");
        return;
    }
    r.frozen=true; // 前置桩据此定格（同原生暂停门：返回当前 PV 时间）
    if(st.studioCameraSupported) st.studioCameraOverride.store(true,std::memory_order_relaxed);
    const int hiddenCharas=SetStudioCharasVisibleSafe(pvGame,false);
    const int music=PauseMusicSafe();
    // 准备会话：当前场按“已替换”处理，隐藏原曲绑定旧舞台的场景 / 灯光 / 道具 Auth3D。
    if(!s.active || s.pvGame!=pvGame) {
        CleanupTargetAuth3d();
        s=Session{};
        s.active=true;
        s.pvGame=pvGame;
        s.pvId=st.pv.pvId;
        s.hideScene=true;
        s.hideLight=true;
        s.keepItems=false;
    }
    s.lighting=LightingMode::Target;
    const uintptr_t fieldBegin=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataBegin);
    const uintptr_t fieldEnd=At<uintptr_t>(pvGame+nl::pv_game::kFieldDataEnd);
    const size_t fieldCount=(fieldBegin && fieldEnd>fieldBegin)?(fieldEnd-fieldBegin)/nl::field::kSize:0;
    s.fieldReplaced.assign(fieldCount,1);
    ApplyStudioMasksSafe(pvGame);
    s.currentFieldReplaced=true;
    Log("摄影棚批量渲染开始（PV"+std::to_string(st.pv.pvId)+"）：缺少缩略图的舞台 "+std::to_string(r.total)+" 个，每批 "
        +std::to_string(r.batchSize)+" 个、共 "+std::to_string(r.batchCount)+" 批；PV 已定格"
        +(st.studioCameraSupported?"，固定正面镜头已接管":"（固定镜头不可用）")
        +(hiddenCharas>=0?("，已隐藏角色="+std::to_string(hiddenCharas)):"（隐藏角色不可用）")
        +(music>0?"，音乐已暂停":music==0?"（没有正在播放的音乐）":"（暂停音乐时发生异常）")+"。");
    SubmitNextBatch();
}

void ResetStudio(const char* reason) {
    auto& r=Studio();
    if(r.phase!=StudioPhase::Idle && r.phase!=StudioPhase::Finished)
        Log(std::string("摄影棚批量渲染因")+reason+"中断：已完成 "+std::to_string(r.done)+"/"+std::to_string(r.total)+"。");
    r=StudioRun{};
    S().studioCameraOverride.store(false,std::memory_order_relaxed);
    S().freezePvData=0;
    if(!SetFreezeCalls(false)) Log("警告：摄影棚未能把 pv_data::ctrl 调用点全部改回。");
}

bool StudioBusy() {
    const auto& r=Studio();
    return r.frozen || (r.phase!=StudioPhase::Idle && r.phase!=StudioPhase::Finished);
}


void TickStudio() {
    auto& st=S();
    auto& r=Studio();
    if(!st.studioSupported) return;
    if(!st.pv.loaded) { if(r.phase!=StudioPhase::Idle || r.attempted) ResetStudio("离开 PV"); return; }
    if(r.pvGame && r.pvGame!=st.pv.pvGame) ResetStudio("切换 PV");
    const uint64_t now=GetTickCount64();
    switch(r.phase) {
    case StudioPhase::Idle: {
        if(r.attempted || !st.settings.thumbnailStudio || !st.pv.started) { r.armTick=0; return; }
        int32_t gameType=-1,titleState=-1;
        bool paused=false;
        if(!ReadPvFrameSafe(st.base,st.pv.pvGame,gameType,paused,titleState) || paused || titleState!=3) { r.armTick=0; return; }
        if(!r.armTick) r.armTick=now;
        if(now-r.armTick>=kStudioArmMs) StartStudio(st.pv.pvGame);
        return;
    }
    case StudioPhase::Loading: {
        if(!st.settings.thumbnailStudio) { FinishStudio("已手动停止"); return; }
        const uintptr_t ts=st.taskStageGet?st.taskStageGet():0;
        int32_t state=-1;
        bool loadEmpty=false;
        if(ts && ReadTaskStageSafe(ts,state,loadEmpty) && state==6 && loadEmpty) {
            auto& s=st.session;
            if(!r.loadedTick) {
                r.loadedTick=now;
                s.lastFieldKnown=true; // 对象集已就绪，可以创建携带的 Auth3D 句柄
                s.lastFieldReplaced=true;
                if(st.settings.verboseLog) Log("摄影棚：第 "+std::to_string(r.batchIndex)+" 批加载完成，用时 "+std::to_string(now-r.tick)+" ms。");
            }
            EnsureTargetAuth3dCreated();
            bool authDone=true;
            for(const auto& t:s.targetAuth) if(!t.created) authDone=false;
            // 创建句柄并调 Handle::load_req 后至少等待 300ms 让 Auth3dManager 完成解析，再切入显示。
            if((authDone && now-r.loadedTick>=300) || now-r.loadedTick>kStudioAuthWaitMs) ShowNextInBatch();
            return;
        }
        if(now-r.tick>kStudioLoadMs) {
            Log("摄影棚：第 "+std::to_string(r.batchIndex)+" 批 "+std::to_string(kStudioLoadMs/1000)+" 秒内未加载完成（TaskStage state="
                +std::to_string(state)+"），跳过本批。");
            r.failed+=r.batch.size();
            SubmitNextBatch();
        }
        return;
    }
    case StudioPhase::Settle:
        if(!st.settings.thumbnailStudio) { FinishStudio("已手动停止"); return; }
        if(now-r.tick>=kStudioSettleMs && (TargetAuthReady(r.current) || now-r.tick>=kStudioSettleMs+kStudioAuthWaitMs)) {
            r.phase=StudioPhase::Capture;
            r.tick=now;
        }
        return;
    case StudioPhase::Capture: {
        const StudioCapture result=st.studioStatus?st.studioStatus(r.currentName):StudioCapture::Failed;
        if(result==StudioCapture::Pending && now-r.tick<kStudioCaptureMs) return;
        if(result==StudioCapture::Done) ++r.done;
        else {
            ++r.failed;
            Log("摄影棚：舞台 "+r.currentName+(result==StudioCapture::Pending?" 截图超时":" 截图失败")+"。");
        }
        if(!st.settings.thumbnailStudio) { FinishStudio("已手动停止"); return; }
        ++r.batchPos;
        ShowNextInBatch();
        return;
    }
    case StudioPhase::Finished:
        return;
    }
}

} // namespace

StudioState GetStudioState() {
    const auto& st=S();
    const auto& r=Studio();
    StudioState out;
    out.supported=st.studioSupported;
    out.running=r.phase==StudioPhase::Loading || r.phase==StudioPhase::Settle || r.phase==StudioPhase::Capture;
    out.finished=r.phase==StudioPhase::Finished && r.total>0;
    out.waitingStart=r.phase==StudioPhase::Idle && st.settings.thumbnailStudio && st.pv.loaded && !r.attempted;
    out.total=r.total;
    out.done=r.done;
    out.failed=r.failed;
    out.batchIndex=r.batchIndex;
    out.batchCount=r.batchCount;
    out.current=r.currentName;
    out.readyForCapture=r.phase==StudioPhase::Capture;
    out.loading=r.phase==StudioPhase::Loading;
    out.startTick=r.startTick;
    return out;
}

RuntimeStatus GetRuntimeStatus() { return S().status; }

LastSwap GetLastSwap() {
    std::lock_guard lock(S().lastMutex);
    return S().last;
}

void SetInputCapture(bool capture) { S().inputCapture.store(capture,std::memory_order_relaxed); }


fs::path ResolveCloudSavePath() {
    std::lock_guard lock(S().settingsMutex);
    return ResolveCloudSavePathLocked();
}

SwapSettings LoadCurrentSettings() {
    ReloadSettingsIfChanged();
    std::lock_guard lock(S().settingsMutex);
    return S().settings;
}

bool SaveCurrentSettings(const SwapSettings& settings) {
    auto& st=S();
    std::lock_guard lock(st.settingsMutex);
    const fs::path cloud=ResolveCloudSavePathLocked();
    bool ok=true;
    if(!cloud.empty()) {
        ok&=SaveCloudMappings(cloud,settings);
        // 本地 settings.ini 同步写回，保留本地偏好并在无云存档环境兜底。
        ok&=SaveSettings(st.settingsPath,settings);
        std::error_code ec;
        st.cloudTime=fs::last_write_time(cloud,ec);
        st.settingsTime=fs::last_write_time(st.settingsPath,ec);
    } else {
        ok=SaveSettings(st.settingsPath,settings);
        std::error_code ec;
        st.settingsTime=fs::last_write_time(st.settingsPath,ec);
    }
    if(ok) st.settings=settings;
    return ok;
}

}

#include "native_hooks.h"
#include "native_layout.h"
#include "utf8_util.h"
#include <Windows.h>
#include <detours.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <cstring>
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

struct Session {
    bool active=false;
    uintptr_t pvGame=0;
    int32_t pvId=0;
    int32_t target=-1;
    std::string targetName;
    LightingMode lighting=LightingMode::Target;
    bool hideScene=true;
    bool hideLight=true;
    bool keepItems=true;
    std::vector<int32_t> taskStageIndices; // 传给 TaskStage 的预加载舞台列表
    std::vector<uint8_t> fieldReplaced;
    std::unordered_map<int32_t,bool> sceneCache; // auth3d uid -> 是否场景 Auth3D
    // 目标舞台自带的常驻场景/灯光 Auth3D（解决地板/天空/主光源缺失）
    std::vector<std::string> targetCategories;
    std::vector<int32_t> targetAuth3dUids;
    std::vector<int32_t> targetHandles;
    bool targetHandlesCreated=false;
    bool targetActive=false;
    bool lastFieldKnown=false;
    bool lastFieldReplaced=false;
    size_t hiddenScene=0;
    size_t hiddenLight=0;
    size_t skippedPvCut=0;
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
    if(s.targetHandles.empty() && s.targetCategories.empty() && s.targetAuth3dUids.empty()) return;
    for(int32_t& h:s.targetHandles) {
        if(st.handleIsValid && st.handleIsValid(&h)) {
            if(st.handleSetVisible) st.handleSetVisible(&h,false);
            if(st.handleSetEnabled) st.handleSetEnabled(&h,false);
            if(st.handleDestroy) st.handleDestroy(&h);
        }
    }
    for(const auto& cat:s.targetCategories) {
        if(st.auth3dCatFree) st.auth3dCatFree(cat.c_str());
    }
    s.targetHandles.clear();
    s.targetCategories.clear();
    s.targetAuth3dUids.clear();
    s.targetHandlesCreated=false;
    s.targetActive=false;
    s.lastFieldKnown=false;
    s.lastFieldReplaced=false;
}

void SetTargetAuth3dActive(bool active) {
    auto& st=S();
    auto& s=st.session;
    if(s.targetHandles.empty() || s.targetActive==active) return;
    s.targetActive=active;
    for(int32_t& h:s.targetHandles) {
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

void EnsureTargetAuth3dCreated() {
    auto& st=S();
    auto& s=st.session;
    // 必须等到首次 change_field（lastFieldKnown=true）才创建句柄：
    // 此时 state 7 已等待 TaskStage 加载完目标舞台对象集，Handle::create 才能正确绑定其中的 3D 对象。
    if(!s.active || !s.lastFieldKnown || s.targetHandlesCreated || s.targetAuth3dUids.empty()) return;
    for(const auto& cat:s.targetCategories) {
        if(!st.auth3dCatDone || !st.auth3dCatDone(cat.c_str())) return;
    }
    s.targetHandlesCreated=true;
    std::string handleList;
    for(const int32_t uid:s.targetAuth3dUids) {
        int32_t h=-1;
        st.handleCreate(&h,uid);
        if(!st.handleIsValid(&h)) continue;
        if(st.handleLoadReq) st.handleLoadReq(&h);
        st.handleSetEnabled(&h,false);
        st.handleSetLooped(&h,true);
        st.handleSetPause(&h,false);
        st.handleSetVisible(&h,false);
        s.targetHandles.push_back(h);
        if(!handleList.empty()) handleList+=",";
        handleList+=std::to_string(uid)+"->"+std::to_string(h);
    }
    SetTargetAuth3dActive(s.lastFieldReplaced);
    Log("目标舞台常驻 Auth3D 已就绪，已创建句柄="+std::to_string(s.targetHandles.size())+"/"+std::to_string(s.targetAuth3dUids.size())
        +" ("+handleList+") 激活="+(s.lastFieldReplaced?"是":"否"));
}

void RequestTargetStageAuth3d(int32_t targetStage,const std::string& targetName,bool includeLight) {
    auto& st=S();
    auto& s=st.session;
    if(!st.auth3dGetUid || !st.auth3dCategory || !st.auth3dCatLoad || !st.auth3dCatDone || !st.handleCreate) return;
    const auto query=QueryTargetStageAuth3d(targetStage,targetName,includeLight);
    std::vector<std::string> names=query.plan.sceneNames;
    if(!query.plan.lightName.empty()) names.push_back(query.plan.lightName);
    if(names.empty()) return;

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
        if(std::find(s.targetAuth3dUids.begin(),s.targetAuth3dUids.end(),uid)==s.targetAuth3dUids.end()) {
            s.targetAuth3dUids.push_back(uid);
            if(!loadedSummary.empty()) loadedSummary+="、";
            loadedSummary+=name+"(uid="+std::to_string(uid)+",cat="+catStr+")";
        }
    }
    if(!s.targetAuth3dUids.empty()) {
        Log("已请求目标舞台常驻 Auth3D（来源 PV"+std::to_string(query.sourcePvId)+" dir='"+query.mdataDir+"'）："+loadedSummary);
    }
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
        st.cloudPath=fs::path(diva::Wide(dir))/L"DivaStageSwap.ini";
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
                st.cloudPath=dirs.front()/L"DivaStageSwap.ini";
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
    if(fs::exists(cloud,ec)) {
        st.cloudTime=fs::last_write_time(cloud,ec);
        st.settings=LoadCombinedSettings(st.settingsPath,cloud);
        Log("已关联 Steam 云存档映射文件："+diva::Utf8(cloud.wstring())+"，"+FormatSettings(st.settings));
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

void PrepareSwapImpl(RawVecI32* indices) {
    auto& st=S();
    CleanupTargetAuth3d();
    st.session=Session{};
    ReloadSettingsIfChanged();

    const uintptr_t pvGame=reinterpret_cast<uintptr_t>(indices)-nl::pv_game::kStageIndices;
    const uintptr_t pvEntry=At<uintptr_t>(pvGame+nl::pv_game::kPvEntry);
    const int32_t pvId=pvEntry ? At<int32_t>(pvEntry) : -1;
    const ActiveSlotInfo activeSlot=ReadActiveSlot();
    const ResolvedTarget resolved=ResolveTarget(st.settings,pvId,activeSlot.slot);
    const std::string& targetName=resolved.stage;
    if(targetName.empty()) {
        RecordLast(pvId,{},0,0,resolved.scope,"未配置");
        if(st.settings.verboseLog) Log("PV"+std::to_string(pvId)+" 未配置目标舞台，保持原样。");
        return;
    }
    const int32_t target=FindStageIndex(targetName);
    if(target<0) {
        RecordLast(pvId,targetName,0,0,resolved.scope,"目标舞台不存在");
        Log("PV"+std::to_string(pvId)+" 目标舞台 "+targetName+" 不在舞台数据库中，保持原样。");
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
    for(size_t i=0;i<fieldCount;++i)
        req.fieldStages.push_back(At<int32_t>(fieldBegin+i*nl::field::kSize+nl::field::kStageIndex));
    req.loadIndices.assign(indices->first,indices->last);

    RemapPlan plan=PlanRemap(req,StageName);
    if(std::find(plan.fieldReplaced.begin(),plan.fieldReplaced.end(),1)==plan.fieldReplaced.end()) {
        RecordLast(pvId,targetName,0,static_cast<int>(fieldCount),resolved.scope,"无可替换场");
        Log("PV"+std::to_string(pvId)+" 没有可替换的 3D 舞台场，保持原样。");
        return;
    }

    for(size_t i=0;i<fieldCount;++i)
        *reinterpret_cast<int32_t*>(fieldBegin+i*nl::field::kSize+nl::field::kStageIndex)=plan.fieldStages[i];

    auto& s=st.session;
    s.active=true;
    s.pvGame=pvGame;
    s.pvId=pvId;
    s.target=target;
    s.targetName=targetName;
    s.lighting=st.settings.lighting;
    s.hideScene=st.settings.hideSceneAuth3d;
    s.hideLight=st.settings.hideLightAuth3d;
    s.keepItems=st.settings.keepOriginalItems;
    s.taskStageIndices=plan.loadIndices;
    s.fieldReplaced=plan.fieldReplaced;

    const auto replacedCount=std::count(plan.fieldReplaced.begin(),plan.fieldReplaced.end(),1);
    RecordLast(pvId,targetName,static_cast<int>(replacedCount),static_cast<int>(fieldCount),resolved.scope,{});
    std::string extra;
    if(!plan.propObjsetStages.empty()) extra+=" 保留原舞台道具对象集="+JoinStages(plan.propObjsetStages);
    std::string sourceTag=resolved.fromSong?"(单曲设置)":"(全局)";
    if(resolved.fromSlot && resolved.matchedSlot.IsValid()) {
        sourceTag=(resolved.fromSong?"(单曲+槽位:":"(全局槽位:")+FormatSlotKey(resolved.matchedSlot)+")";
    }
    Log("PV"+std::to_string(pvId)+" 舞台替换：目标="+std::to_string(target)+"("+targetName+")"
        +" 替换field="+std::to_string(replacedCount)+"/"+std::to_string(fieldCount)
        +" 范围="+ScopeName(resolved.scope)+sourceTag
        +" 原舞台="+JoinStages(plan.replacedStages)
        +" 预加载 "+JoinStages(req.loadIndices)+" -> "+JoinStages(plan.loadIndices)
        +extra
        +" 光照="+LightingName(s.lighting)
        +" 屏蔽场景Auth3D="+(s.hideScene?"是":"否")
        +" 屏蔽灯光Auth3D="+(s.hideLight?"是":"否")
        +" 保留原曲道具="+(s.keepItems?"是":"否"));

    const bool targetWasInOriginal=std::find(req.loadIndices.begin(),req.loadIndices.end(),target)!=req.loadIndices.end();
    if(!targetWasInOriginal) {
        RequestTargetStageAuth3d(target,targetName,s.lighting==LightingMode::Target);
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
            if(IsSceneHandle(it)) { DisableHandle(it); ++s.hiddenScene; }
        }
    }
    if(s.hideLight) {
        auto* light=reinterpret_cast<int32_t*>(f+nl::field::kLightAuth3d);
        if(S().handleIsValid(light)) { DisableHandle(light); ++s.hiddenLight; }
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
        if(!S().session.keepItems) WriteIndicesSafe(indices,load.data(),load.size());
        S().originalSetStageIndices(&local);
        if(S().session.keepItems) LogHrcSets(original);
        return;
    }
    S().originalSetStageIndices(indices);
}

void __fastcall HookTaskStageClose() {
    CleanupTargetAuth3d();
    S().session.active=false;
    S().originalTaskStageClose();
}

void __fastcall HookChangeField(uintptr_t pvGame,size_t field,int64_t dscTime,int64_t currTime) {
    S().originalChangeField(pvGame,field,dscTime,currTime);
    auto& s=S().session;
    if(!s.active || pvGame!=s.pvGame) return;
    ApplyFieldMasks(pvGame,field);
    s.lastFieldKnown=true;
    s.lastFieldReplaced=(field<s.fieldReplaced.size() && s.fieldReplaced[field]!=0);
    EnsureTargetAuth3dCreated();
    SetTargetAuth3dActive(s.lastFieldReplaced);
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

void* __fastcall HookInput(int32_t player) {
    // 面板打开时玩家 0 读到玩家 1 的（空）输入，游戏菜单不再响应；其他玩家原样返回。
    if(S().inputCapture.load(std::memory_order_relaxed) && player==0) return S().originalInput(1);
    return S().originalInput(player);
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
    const bool inputOk=CheckInputSite(b+nl::rva::kGetInputState);
    if(inputOk) st.originalInput=reinterpret_cast<InputFn>(b+nl::rva::kGetInputState);

    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalChangeField),reinterpret_cast<PVOID>(HookChangeField));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalSetStageIndices),reinterpret_cast<PVOID>(HookSetStageIndices));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalTaskStageClose),reinterpret_cast<PVOID>(HookTaskStageClose));
    DetourAttach(reinterpret_cast<PVOID*>(&st.originalSetPvCut),reinterpret_cast<PVOID>(HookSetPvCut));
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
    Log(std::string("构建校验通过，已安装 change_field / task_stage_set_stage_indices / task_stage_close / set_pv_cut")
        +(inputOk?" / GetInputState":"")+" Hook。");
}

void TickRuntime() {
    if(S().session.active && !S().session.targetHandlesCreated && !S().session.targetAuth3dUids.empty()) {
        EnsureTargetAuth3dCreated();
    }
}

RuntimeStatus GetRuntimeStatus() { return S().status; }

LastSwap GetLastSwap() {
    std::lock_guard lock(S().lastMutex);
    return S().last;
}

void SetInputCapture(bool capture) { S().inputCapture.store(capture,std::memory_order_relaxed); }

ActiveSlotInfo ReadActiveSlot() {
    // 1. 优先探测 DivaExtraModuleSets.dll 导出的当前活跃槽位（支持 A–Z / 1–10）。
    using DemsGetActiveSlotFn=int(__cdecl*)(int*,int*,int*,int*);
    if(HMODULE dems=GetModuleHandleW(L"DivaExtraModuleSets.dll")) {
        if(auto fn=reinterpret_cast<DemsGetActiveSlotFn>(GetProcAddress(dems,"DemsGetActiveSlot"))) {
            int kind=0,index=0,pvId=0,enabled=0;
            if(fn(&kind,&index,&pvId,&enabled)==1) {
                SlotRef slot{kind==1?SlotKind::Song:SlotKind::Shared,index};
                if(slot.IsValid()) {
                    return ActiveSlotInfo{slot,enabled!=0,true};
                }
            }
        }
    }
    // 2. 回退读取游戏原生存档中的当前套装范围（0..2 共通 A/B/C，3 单曲 1）。
    const auto& st=S();
    if(st.base && st.status.buildSupported) {
        const uintptr_t save=CallGetSaveDataSafe(st.base);
        int32_t scope=-1;
        if(save && ReadNativeScopeSafe(save,&scope)) {
            if(scope>=0 && scope<=2) return ActiveSlotInfo{SlotRef{SlotKind::Shared,scope},false,true};
            if(scope==3) return ActiveSlotInfo{SlotRef{SlotKind::Song,0},false,true};
        }
    }
    return {};
}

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

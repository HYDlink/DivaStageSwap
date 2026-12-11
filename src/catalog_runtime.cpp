#include "catalog_runtime.h"
#include "native_hooks.h"
#include "native_layout.h"
#include <Windows.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <future>
#include <mutex>
#include <sstream>

namespace diva::stageswap {
namespace {
namespace nl=native;
namespace fs=std::filesystem;

template<class T> bool ReadAt(uintptr_t address,T& out) {
    if(!address) return false;
    SIZE_T got=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),&out,sizeof(T),&got) && got==sizeof(T);
}

std::string ReadMsvcString(uintptr_t at) {
    uint64_t len=0,cap=0;
    if(!ReadAt(at+0x10,len) || !ReadAt(at+0x18,cap) || len==0 || len>1024 || cap<len) return {};
    uintptr_t buf=at;
    if(cap>=16 && (!ReadAt(at,buf) || !buf)) return {};
    std::string out(static_cast<size_t>(len),'\0');
    SIZE_T got=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(buf),out.data(),static_cast<SIZE_T>(len),&got) || got!=len) return {};
    // 只接受合法 UTF-8。
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,out.data(),static_cast<int>(out.size()),nullptr,0)) return {};
    return out;
}

using StageCountFn=int32_t(__fastcall*)();
using StageNameFn=const char*(__fastcall*)(int32_t);
using LanguageDirFn=const char*(__fastcall*)();

bool CallStageCount(uintptr_t base,int32_t& out) {
    __try { out=reinterpret_cast<StageCountFn>(base+nl::rva::kStageDbGetCount)(); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// 名称复制到 buffer（最多 63 字节）；返回是否成功。
bool CallStageName(uintptr_t base,int32_t index,char* buffer,size_t size) {
    __try {
        const char* name=reinterpret_cast<StageNameFn>(base+nl::rva::kStageDbGetName)(index);
        if(!name) { buffer[0]='\0'; return true; }
        size_t i=0;
        for(;i+1<size && name[i];++i) buffer[i]=name[i];
        buffer[i]='\0';
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallLanguageDir(uintptr_t base,char* out) {
    __try {
        const unsigned char expected[]={0xE8,0xF6,0xF4,0x08,0x00};
        if(std::memcmp(reinterpret_cast<const void*>(base+nl::rva::kGetLanguageDirectoryCall),expected,sizeof(expected))) return false;
        const char* dir=reinterpret_cast<LanguageDirFn>(base+nl::rva::kGetLanguageDirectory)();
        if(!dir) return false;
        for(size_t n=0;n<32;++n) { out[n]=dir[n]; if(!out[n]) return true; }
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    return false;
}

std::string ReadTextFile(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    if(!in) return {};
    std::ostringstream buf;
    buf<<in.rdbuf();
    auto s=buf.str();
    if(s.size()>=3 && static_cast<unsigned char>(s[0])==0xEF) s.erase(0,3);
    return s;
}

// DivaInGameSearch 的参照表与个人别名（只读，可选）。
std::map<int32_t,SongReference> LoadReference(const fs::path& gameRoot) {
    std::map<int32_t,SongReference> out;
    try {
        const auto dir=gameRoot/L"mods"/L"DivaInGameSearch";
        out=ParseSongReference(ReadTextFile(dir/L"song_aliases_reference.toml"));
        for(auto& [id,ref]:ParseSongReference(ReadTextFile(dir/L"song_aliases.toml"))) {
            auto& dst=out[id];
            if(!ref.aliases.empty()) dst.aliases=ref.aliases;
            if(dst.original.empty()) dst=ref;
        }
    } catch(...) { out.clear(); }
    return out;
}
}

struct CatalogRuntime::Impl {
    uintptr_t base=0;
    fs::path gameRoot;
    fs::path modHome;
    std::atomic<bool> wanted{false};

    mutable std::mutex publishMutex;
    std::shared_ptr<const StageCatalog> published;
    uint64_t generation=0;

    // 只在游戏帧线程访问。
    enum class Phase { Idle, Stages, Songs, Finalizing } phase=Phase::Idle;
    std::shared_ptr<StageCatalog> building;
    std::vector<uintptr_t> entries;
    uintptr_t tableBegin=0,tableEnd=0;
    int32_t stageCount=0;
    size_t cursor=0;
    uint64_t nextAttempt=0;
    uint64_t nextVerify=0;
    size_t lastSongCount=0;
    int32_t lastStageCount=0;
    std::future<std::map<int32_t,SongReference>> referenceFuture;
    std::future<std::shared_ptr<StageCatalog>> finalizeFuture;

    void Publish(std::shared_ptr<StageCatalog> cat) {
        std::lock_guard lock(publishMutex);
        cat->generation=++generation;
        published=std::move(cat);
    }
    void Fail(const std::string& reason) {
        building.reset();
        entries.clear();
        phase=Phase::Idle;
        nextAttempt=GetTickCount64()+2000;
        bool hadReady=false;
        {
            std::lock_guard lock(publishMutex);
            hadReady=published && published->ready;
        }
        // 已有可用目录时保留旧快照（例如数量暂时不可读），只在从未就绪时发布原因。
        if(!hadReady) {
            auto cat=std::make_shared<StageCatalog>();
            cat->reason=reason;
            Publish(cat);
        }
    }

    bool ReadEntryTable(uintptr_t& begin,uintptr_t& end) {
        return ReadAt(base+nl::rva::kPvDb+nl::pv_db::kEntriesBegin,begin) && ReadAt(base+nl::rva::kPvDb+nl::pv_db::kEntriesEnd,end)
            && begin && end>begin && (end-begin)%sizeof(uintptr_t)==0 && (end-begin)/sizeof(uintptr_t)<=20000;
    }

    void Start() {
        uintptr_t begin=0,end=0;
        std::array<unsigned char,8> code{};
        int32_t disp=0;
        if(!ReadAt(base+nl::rva::kGetPvDb,code) || code[0]!=0x48 || code[1]!=0x8D || code[2]!=0x05 || code[7]!=0xC3) { Fail("pv_db 获取器特征不符"); return; }
        std::memcpy(&disp,code.data()+3,4);
        if(base+nl::rva::kGetPvDbLeaEnd+disp!=base+nl::rva::kPvDb) { Fail("pv_db 地址与获取器不一致"); return; }
        if(!ReadEntryTable(begin,end)) { Fail("pv_db 尚未就绪"); return; }
        if(!CallStageCount(base,stageCount) || stageCount<=0 || stageCount>20000) { Fail("舞台数据库尚未就绪"); return; }
        entries.resize((end-begin)/sizeof(uintptr_t));
        SIZE_T got=0;
        if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(begin),entries.data(),end-begin,&got) || got!=end-begin) { Fail("pv_db 列表不可读"); return; }
        tableBegin=begin;
        tableEnd=end;
        cursor=0;
        building=std::make_shared<StageCatalog>();
        building->stages.reserve(static_cast<size_t>(stageCount));
        building->songs.reserve(entries.size());
        if(!referenceFuture.valid()) {
            const auto root=gameRoot;
            try { referenceFuture=std::async(std::launch::async,[root]{ return LoadReference(root); }); } catch(...) {}
        }
        phase=Phase::Stages;
    }

    void TickStages() {
        for(int n=0;n<256 && cursor<static_cast<size_t>(stageCount);++n,++cursor) {
            char name[64]{};
            if(!CallStageName(base,static_cast<int32_t>(cursor),name,sizeof(name))) { Fail("舞台名称读取异常"); return; }
            CatalogStage st;
            st.index=static_cast<int32_t>(cursor);
            st.name=name;
            building->stages.push_back(std::move(st));
        }
        if(cursor>=static_cast<size_t>(stageCount)) { cursor=0; phase=Phase::Songs; }
    }

    // 读取一首歌的 field 舞台：取 field 最多的难度/版本。
    bool ReadSong(uintptr_t entry,CatalogSong& song) {
        int32_t id=-1;
        if(!ReadAt(entry+nl::pv_db::kEntryId,id) || id<=0 || id>=1000000) return false;
        song.pvId=id;
        song.name=ReadMsvcString(entry+nl::pv_db::kEntrySongName);
        song.reading=ReadMsvcString(entry+nl::pv_db::kEntrySongNameReading);
        std::vector<std::pair<int32_t,int32_t>> best; // (field 编号, stage)
        for(int d=0;d<5;++d) {
            uintptr_t vb=0,ve=0;
            const uintptr_t vec=entry+nl::pv_db::kEntryDifficulties+d*nl::pv_db::kDifficultyVectorStride;
            if(!ReadAt(vec,vb) || !ReadAt(vec+8,ve)) return false;
            if(!vb || ve<=vb) continue;
            if((ve-vb)%nl::pv_db::kDifficultySize || (ve-vb)/nl::pv_db::kDifficultySize>8) return false;
            for(uintptr_t diff=vb;diff<ve;diff+=nl::pv_db::kDifficultySize) {
                uintptr_t fb=0,fe=0;
                if(!ReadAt(diff+nl::pv_db::kDifficultyFieldsBegin,fb) || !ReadAt(diff+nl::pv_db::kDifficultyFieldsEnd,fe)) return false;
                if(!fb || fe<=fb) continue;
                if((fe-fb)%nl::pv_db::kFieldSize || (fe-fb)/nl::pv_db::kFieldSize>1000) return false;
                const size_t count=(fe-fb)/nl::pv_db::kFieldSize;
                if(count<=best.size()) continue;
                // 整块读取，避免逐字段系统调用。
                std::vector<unsigned char> block(count*nl::pv_db::kFieldSize);
                SIZE_T got=0;
                if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(fb),block.data(),block.size(),&got) || got!=block.size()) return false;
                std::vector<std::pair<int32_t,int32_t>> fields;
                std::vector<bool> seen(1001,false);
                bool indexUsable=true;
                for(size_t i=0;i<count;++i) {
                    int32_t index=0,stage=-1;
                    std::memcpy(&index,block.data()+i*nl::pv_db::kFieldSize+nl::pv_db::kFieldIndex,4);
                    std::memcpy(&stage,block.data()+i*nl::pv_db::kFieldSize+nl::pv_db::kFieldStageIndex,4);
                    if(stage<-1 || stage>=stageCount) return false;
                    if(index<0 || index>1000 || seen[static_cast<size_t>(index)]) indexUsable=false;
                    else seen[static_cast<size_t>(index)]=true;
                    fields.push_back({index,stage});
                }
                // field 编号不可用时按顺序编号（field.01 起）。
                if(!indexUsable) for(size_t i=0;i<fields.size();++i) fields[i].first=static_cast<int32_t>(i+1);
                best=std::move(fields);
            }
        }
        int32_t maxIndex=-1;
        for(const auto& [index,stage]:best) { (void)stage; maxIndex=std::max(maxIndex,index); }
        song.fieldStages.assign(static_cast<size_t>(maxIndex+1),-1);
        for(const auto& [index,stage]:best) song.fieldStages[static_cast<size_t>(index)]=stage;
        // field 0 不是真实场景（pv_field 从 field.01 开始），保留占位以便编号对应。
        return true;
    }

    void TickSongs() {
        uintptr_t begin=0,end=0;
        if(!ReadEntryTable(begin,end) || begin!=tableBegin || end!=tableEnd) { Fail("pv_db 在读取过程中变化"); return; }
        for(int n=0;n<16 && cursor<entries.size();++n,++cursor) {
            CatalogSong song;
            if(!ReadSong(entries[cursor],song)) { Fail("pv_db 结构与已核查布局不符（条目 "+std::to_string(cursor)+"）"); return; }
            building->songs.push_back(std::move(song));
        }
        if(cursor<entries.size()) return;
        // 原始数据读完：派生计算放到后台线程，避免帧内卡顿。
        auto raw=std::move(building);
        building.reset();
        lastSongCount=entries.size();
        lastStageCount=stageCount;
        entries.clear();
        auto ref=std::make_shared<std::future<std::map<int32_t,SongReference>>>(std::move(referenceFuture));
        const fs::path aliasFile=modHome.empty()?fs::path{}:modHome/L"stage_aliases.toml";
        try {
            finalizeFuture=std::async(std::launch::async,[raw,ref,aliasFile]() {
                std::map<int32_t,SongReference> reference;
                try { if(ref->valid()) reference=ref->get(); } catch(...) {}
                // 可选舞台别名表（玩家可编辑；缺失或读取失败时为空）。
                std::map<std::string,std::string> aliases;
                try { if(!aliasFile.empty()) aliases=ParseStageAliases(ReadTextFile(aliasFile)); } catch(...) {}
                FinalizeCatalog(*raw,reference,aliases);
                raw->ready=true;
                return raw;
            });
            phase=Phase::Finalizing;
        } catch(...) {
            Fail("目录后台整理线程启动失败");
        }
    }

    void TickFinalize() {
        if(!finalizeFuture.valid() || finalizeFuture.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
        try {
            auto cat=finalizeFuture.get();
            Publish(cat);
        } catch(...) {
            Fail("目录整理失败");
            return;
        }
        phase=Phase::Idle;
        nextVerify=GetTickCount64()+5000;
    }

    // 已就绪后低频核对：pv_db 或舞台数量变化（极少见，如运行中重载）则重建。
    void Verify() {
        const auto now=GetTickCount64();
        if(now<nextVerify) return;
        nextVerify=now+5000;
        uintptr_t begin=0,end=0;
        int32_t count=0;
        if(!ReadEntryTable(begin,end) || !CallStageCount(base,count)) return;
        if((end-begin)/sizeof(uintptr_t)!=lastSongCount || count!=lastStageCount) Start();
    }
};

CatalogRuntime::Impl& CatalogRuntime::I() const {
    return *impl_;
}

void CatalogRuntime::Initialize(uintptr_t base,const fs::path& gameRoot,const fs::path& modHome) {
    if(!impl_) impl_=std::make_shared<Impl>();
    impl_->base=base;
    impl_->gameRoot=gameRoot;
    impl_->modHome=modHome;
    if(!base) {
        auto cat=std::make_shared<StageCatalog>();
        cat->reason="游戏构建未通过核对";
        impl_->Publish(cat);
    }
}

void CatalogRuntime::Request() {
    if(impl_) impl_->wanted.store(true);
}

void CatalogRuntime::Tick() {
    if(!impl_ || !impl_->base || !impl_->wanted.load()) return;
    auto& d=*impl_;
    try {
        switch(d.phase) {
        case Impl::Phase::Idle: {
            bool ready=false;
            { std::lock_guard lock(d.publishMutex); ready=d.published && d.published->ready; }
            if(ready) { d.Verify(); break; }
            if(GetTickCount64()>=d.nextAttempt) d.Start();
            break;
        }
        case Impl::Phase::Stages: d.TickStages(); break;
        case Impl::Phase::Songs: d.TickSongs(); break;
        case Impl::Phase::Finalizing: d.TickFinalize(); break;
        }
    } catch(...) {
        // 异常不得穿过游戏帧回调。
        d.building.reset();
        d.entries.clear();
        d.phase=Impl::Phase::Idle;
        d.nextAttempt=GetTickCount64()+5000;
    }
}

std::shared_ptr<const StageCatalog> CatalogRuntime::Snapshot() const {
    if(!impl_) return {};
    std::lock_guard lock(impl_->publishMutex);
    return impl_->published;
}

SongSelectState CatalogRuntime::ReadSongSelect() const {
    SongSelectState s;
    if(!impl_ || !impl_->base) return s;
    const uintptr_t base=impl_->base;
    // PS4 Future Tone UI 分支：ps4.dll 会覆写 kPvSelectorSwitch 为假缓冲区，必须改读 PVselPS4Ctrl 捕获的真实实例。
    if(IsFutureToneMode()) {
        uintptr_t custCtrl=0;
        if(ReadAt(base+nl::rva::kCustomizeTask+nl::customize_task::kController,custCtrl) && custCtrl!=0) return s;
        const uintptr_t ps4Sel=ActivePvSelPs4();
        if(!ps4Sel || IsPs4SurvivalMode()) return s;
        int32_t state68=0,state6C=0,pv=0;
        if(!ReadAt(ps4Sel+nl::pv_sel_ps4::kConfirmState,state68) || !ReadAt(ps4Sel+nl::pv_sel_ps4::kState,state6C)) return s;
        if(!ReadAt(ps4Sel+nl::pv_sel_ps4::kPvId,pv)) return s;
        if(pv==-2) {
            uintptr_t data2=0,entry=0;
            int32_t randId=0;
            if(ReadAt(ps4Sel+nl::pv_sel_ps4::kRandomPv,data2) && data2
                && ReadAt(data2,entry) && entry && ReadAt(entry,randId) && randId>0 && randId<1000000)
                pv=randId;
        }
        const bool isPlaylist=IsPs4PlaylistMode();
        // 实机核对（2026-12-11）：按确认后 state68/state6C 依次经过 (6,7) -> (7,8) -> (8,8)，合并 7/8 消除两帧 PV-1 闪烁。
        const bool confirming=!isPlaylist && (state6C==nl::pv_sel_ps4::kConfirmSetup || state6C==nl::pv_sel_ps4::kConfirmWindow || state68==nl::pv_sel_ps4::kConfirmWindow);
        const bool browsing=state6C==nl::pv_sel_ps4::kStateIdle && !confirming;
        s.selectorState=confirming?(state68==nl::pv_sel_ps4::kConfirmWindow?state68:state6C):state6C;
        if(pv<=0 || pv>=1000000) return s;
        if(!browsing && !confirming) return s;
        s.inSongSelect=browsing;
        s.confirming=confirming;
        s.pvId=pv;
        return s;
    }
    int32_t mode=0,sub=0;
    uintptr_t sel=0;
    int32_t state=0,pv=0;
    if(!ReadAt(base+nl::rva::kModeInfo+nl::mode_info::kCurrent,mode) || !ReadAt(base+nl::rva::kModeInfo+nl::mode_info::kSubCurrent,sub)) return s;
    if(mode!=nl::mode_info::kModeGame || (sub!=nl::mode_info::kSubPvSel && sub!=nl::mode_info::kSubPlaylistSel)) return s;
    if(!ReadAt(base+nl::rva::kPvSelectorSwitch,sel) || !sel) return s;
    if(!ReadAt(sel+nl::pv_selector::kState,state)) return s;
    s.selectorState=state;
    if(!ReadAt(sel+nl::pv_selector::kPvId,pv) || pv<=0 || pv>=1000000) return s;
    const bool confirming=sub==nl::mode_info::kSubPvSel
        && (state==nl::pv_selector::kStateConfirmSetup || state==nl::pv_selector::kStateConfirmWindow);
    if(state!=nl::pv_selector::kStateIdle && !confirming) return s;
    s.inSongSelect=state==nl::pv_selector::kStateIdle;
    s.confirming=confirming;
    s.pvId=pv;
    return s;
}

std::string CatalogRuntime::GameLanguage() const {
    if(!impl_ || !impl_->base) return {};
    char dir[32]{};
    if(!CallLanguageDir(impl_->base,dir)) return {};
    const std::string path(dir);
    const auto slash=path.find_last_of('/');
    const auto lang=slash==std::string::npos?path:path.substr(slash+1);
    for(const auto* valid:{"jp","en","cn","tw","kr","fr","ge","it","sp"}) if(lang==valid) return lang;
    return {};
}

CatalogRuntime& Catalog() {
    static CatalogRuntime* c=new CatalogRuntime;
    return *c;
}

}
